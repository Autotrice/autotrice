/** @file sim_driver.h
 *  @brief class Sim: one game, or one card probe, played through the server's command handlers. Its members are defined
 * in sim_driver.cpp (setup, the bot, invariants), sim_probes.cpp and sim_scenario_emit.cpp.
 *  @ingroup Tests
 */

#ifndef SIM_DRIVER_H
#define SIM_DRIVER_H

#include "sim_env.h"

namespace sim
{

/// One simulated game. Everything the bot does is a GameCommand sent through Server_Player::processGameCommand.
class Sim
{
public:
    explicit Sim(const Options &_opt);

    ~Sim();

    Result run();

private:
    struct Violation
    {
        QString what;
    };

    Options opt;
    SeededRng seededRng;
    Result result;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[SEATS];
    QuietUserInterface *uis[SEATS] = {};
    Server_Game *game = nullptr;
    Server_Player *players[SEATS] = {};
    DeckFile decks[SEATS];
    int initialCards[SEATS] = {};
    QMap<QString, CardFacts> facts;
    QStringList commandLog;
    QStringList notes;
    int turnActions = 0;
    int phaseActions = 0;
    int turnsDone = 0;
    int promptsAccepted = 0; ///< answerPrompts: answers the server accepted (a cancel is not one)
    int promptsRejected = 0; ///< answerPrompts: prompts it could only cancel or that a refused answer closed
    QStringList
        exileCounterTypes; ///< counter types the loaded scripts name: their cards may keep them in exile (invariant 3)
    bool failed = false;
    Response::ResponseCode lastCode = Response::RespOk;
    ResponseContainer *lastRc = nullptr;
    QString lastRefusalReason; ///< reason of the RESOLVE_REFUSED notice the last command raised (empty when none)

    // ----- failure plumbing ----------------------------------------------------------------------------------------

    bool fail(const QString &invariant, const QString &detail);

    QString repro() const;

    QString board() const;

    /// Failure bundle: transcripts/<run-id>/{repro.txt, violation.txt, commands.txt, last30.txt, board.txt}.
    void writeBundle();

    // ----- policy and probe helpers --------------------------------------------------------------------------------

    SeededRng botRng; ///< adversarial choices; separate from the game's rng so the policy never shifts a shuffle
    SeededRng probeRng;
    bool probesDisabled = false; ///< after an XFAIL the state may have diverged; stop probing this game
    int promptsAnswered = 0;
    QList<GameCommand> answerLog; ///< every accepted prompt answer, index = promptsAnswered at the time it was given
    /// An option an answer picked, by what it is: the option order can change on a redo.
    struct PickedOption
    {
        QString label;
        int playerId = -1;
        QString zone;
        int cardId = -1;
    };
    static PickedOption pickedOption(const ServerInfo_Prompt::Option &option);
    QList<QList<PickedOption>> answerPicks; ///< the options each logged answer picked
    QList<QList<PickedOption>> replayPicks;
    QList<GameCommand>
        replayAnswers; ///< answers a redo gives first, in order, so it makes the same choices as the first resolve
    int replayUsed = 0;
    int promptsClosedByRefusal =
        0; ///< answers the server refused that still closed the prompt (the spell stays on the stack)

    bool adversarial() const;

    int pickIndex(int n);

    bool coin(int percent = 50);

    bool sampleProbe();

    int poolTotal(int seat) const;

    /// An undo history entry as far as the check for a pushed-out resolve needs it.
    struct HistoryEntry
    {
        int id;
        bool step;    ///< a server step: not counted toward the history's limit
        bool resolve; ///< a spell, combat damage or a state-based action: what "last resolve" can name
        QString label;
    };
    /// The full game state as diffable lines: every card of every zone (ServerInfo_Card is the same view the
    /// reconnect snapshot serialises), player counters, the mana pool, and the omniscient snapshot minus its player
    /// list (stack order, combat, prompt, statics, phase). Library order is kept apart: a shuffle is not undoable.
    struct Dump
    {
        QStringList lines;
        QStringList order; ///< library positions
        QStringList
            triggerLines; ///< lines with trigger-offer ids replaced by their source (xfail redo-trigger-id only)
        QList<HistoryEntry> history; ///< oldest first
    };

    /// Protobuf text format flattened to one "path.field: value" line per scalar, so a diff names the field.
    static QStringList flatten(const QString &prefix, const QString &text);

    Dump dumpState() const;

    static QString diffLines(const QStringList &before, const QStringList &after);

    /// Resolve-history ids are monotonic and never reused, so a redone resolve legitimately gets a new one:
    /// compare the entries by position instead of by absolute id.
    static Dump withResolveIdsByPosition(Dump d);

    /// Empty when the two dumps agree; library order only counts when @p compareOrder.
    mutable bool lastTriggerIdOnly = false; ///< the last mismatch differed only in trigger-offer card ids
    mutable bool lastPtOnly = false;        ///< the last mismatch differed only in a card's pt field
    int newHistoryRecords = 0; ///< non-step history records the probed command added (see compareDumps' cap check)
    mutable bool lastIdOnly = false; ///< the last mismatch differed only in card ids (same names, zones and state)

    /// A dump line or library-order entry without the card ids in it, so cards compare by name, zone and state.
    static QString stripCardIds(QString l);
    /// @p pre without its last resolve when the probed command pushed that resolve out of the full history, so that no
    /// undo can name it again. The ids must prove it: the history drops its oldest entry first and ids only go up, so
    /// the resolve has to be gone already in @p post (before the undo), older than all that is left there and in
    /// @p got, with the history at its limit. Anything else stays in, and is reported when @p got lacks it.
    Dump withoutPushedOutResolve(const Dump &pre, const Dump &post, const Dump &got);

    QString compareDumps(const Dump &want, const Dump &got, bool compareOrder) const;

    QString compareDumpsExact(const Dump &want, const Dump &got, bool compareOrder) const;

    /// Known server bugs the probe finds. A hit is logged as XFAIL and does not fail the run; keys are
    /// "<probe kind>:<spell or card name>" prefixes. Each needs a note saying what is wrong and where.
    struct Xfail
    {
        const char *kind;     ///< probe kind prefix, e.g. "undo-resolve"
        const char *contains; ///< text every mismatch of this bug has in its diff (unused when @c shape is set)
        int shape;            ///< 0 = text match, 1 = only trigger-offer ids differ, 2 = only a pt field differs
        const char *note;
        bool keepProbing; ///< the leftover state is harmless, so later probes stay valid
    };
    static const QList<Xfail> &knownXfails();

    void noteXfailOnce(const QString &key, const QString &note);

    /// A probe mismatch. @p soft (a prompt was involved): warning only. Known bug: XFAIL. Otherwise a failure.
    bool attackSoft =
        false; ///< inside probeAttack: undo mismatches become the probe's finding instead of failing the run

    void reportProbe(const QString &kind, const QString &subject, const QString &diff, bool soft);

    /// Undo then redo a completed resolve (or combat damage). @p pre was taken before @p command was sent, and the
    /// command has succeeded. Undo must give @p pre back; the redo must give the state before the undo back.
    void probeResolve(int seat,
                      const GameCommand &command,
                      const QString &subject,
                      const Dump &pre,
                      quint64 rngBefore,
                      int promptsBefore,
                      bool combat,
                      int tokenSource = -1,
                      int tokenIndex = -1);

    /// Undo then redo one mana tap. @p pre was taken before @p tap, which succeeded.
    void probeMana(int seat, const GameCommand &tap, const QString &subject, const Dump &pre);

    /// A legal-but-odd answer to a prompt: random subsets between min and max (often the extremes), the decline option
    /// of an UNLESS_PAY, lopsided divisions, shuffled orders.
    GameCommand adversarialAnswer(const ServerInfo_Prompt &prompt);

    // ----- sending -------------------------------------------------------------------------------------------------

    int life(int p) const;

    static QString seatName(int p);

    int seatOf(const Server_Player *p) const;

    Server_CardZone *zone(int seat, const char *name) const;

    /// Sends one command as @p seat. The response container of the last call stays readable until the next send.
    Response::ResponseCode send(int seat, const GameCommand &command, const QString &note = QString());

    /// Passes a step or the turn as a player does: when the server refuses because a trigger waits (#3313), resolves
    /// what waits, moves off the stack what doesn't resolve, and passes again.
    void sendPass(int seat, const GameCommand &pass, const QString &note);

    void newPhase(int phase);

    // ----- game setup ----------------------------------------------------------------------------------------------

    QString loadScripts();

    bool startGame();

    // ----- single-card probe (--probe-card) -------------------------------------------------------------------------

    bool arrowFromServerList = false; ///< an arrow of this probe was drawn from the server's legal-target list
    QString finding;                  ///< first soft finding of the probe: "<outcome>|<detail>"

    void probeFinding(const QString &outcome, const QString &detail);

    static DeckFile probeDeck(const QString &label, const QMap<QString, int> &counts);

    /// First card named @p name in one of @p zones of @p seat, not in @p exclude.
    Server_Card *
    findNamed(int seat, const QString &name, const QStringList &zones, const QSet<int> &exclude = {}) const;

    /// Moves a card from wherever it is (hand or deck) to @p to.
    Server_Card *bring(int seat, const QString &name, const char *to, const QSet<int> &exclude = {});

    /// Taps sources for @p cost's mana symbols into the pool. False when the seat cannot afford it.
    bool fillPool(int me, const QString &cost, int skipCardId, int &tapped);

    void runProbe();

    /// What a card's script says about triggers that fire when the card itself attacks.
    struct AttackTrigger
    {
        int kind = 0; ///< 0 none, 1 conditional (attack anyway, no verdict), 2 unconditional (the server must offer it)
        bool mana = false; ///< the trigger adds mana (Firebending, or Execute$ an SVar with DB$ Mana)
    };

    /// Detects attack triggers of the card itself: "T:Mode$ Attacks" with ValidCard$ Card.Self, and the keywords that
    /// are attack triggers. Kept small on purpose: Exalted (attacks alone, another creature's), Raid (not a trigger),
    /// Afflict (fires when blocked), Training and Mentor (need a second attacker with other power) are not in it, nor
    /// are Dethrone and Provoke. Triggers carrying a condition (a Present/CheckSVar clause, "attacks alone", a defender
    /// restriction, a Card.Self+filter) still get the attack but give no "not offered" verdict.
    static AttackTrigger attackTriggerOf(const QString &script);

    int stackTotal() const;

    /// Attacks the opponent with the probed card (when its script has an attack trigger), resolves what the server
    /// offers, undo/redo-probes each resolve, and carries on through blockers, combat damage and end of combat.
    void probeAttack(const QString &card);

    // ----- trigger exercise (probeTriggers) -------------------------------------------------------------------------

    QString watchName; ///< probeTriggers: a stack item carrying this name is a trigger of the probed card
    bool watchSeen = false;

    /// Marks watchSeen when any stack holds an item named like the probed card (its trigger, offered or stacked).
    void noteWatchedItems();

    /// One way of causing an event: who it happens to, what it is, and the commands that cause it.
    struct EventVariant
    {
        QString label;
        int seat = 0; ///< the player (or controller) the event happens to
        bool token = false;
        bool creature = true;
        bool spellInstant = false; ///< SpellCast: a Lightning Bolt (else a Grizzly Bears)
        std::function<bool()> run; ///< false: the event could not be caused (skip, not a finding)
    };

    /// Does the Valid filter @p filter accept @p v? -1: the filter uses a part this probe cannot judge (skip the
    /// trigger).
    static int filterAccepts(const QString &filter, const EventVariant &v, bool spell);

    static int phaseOfName(const QString &n);

    void untapLands(int seat);

    bool makeTokens(int seat, int count);

    void giveRedGreenLands(int seat);

    /// A copy of @p name in @p seat's hand: from the hand or library, else back from the graveyard (the probe's setup
    /// parked one there).
    Server_Card *fetchToHand(int seat, const QString &name);

    bool enterCreature(int seat);

    bool castBoltFor(int seat);

    bool killBears(int seat);

    /// Runs @p v and reports whether the probed card's trigger showed up. @p ran is false when the event could not be
    /// caused.
    bool tryVariant(const QString &card, const EventVariant &v, bool *ran);

    /// Causes events matching each trigger line of the probed card and checks the server offers or stacks its trigger.
    void probeTriggers(const QString &card);

    // ----- scenario recording (--emit-scenario) ---------------------------------------------------------------------

    bool recordSteps = false;

    static QString scenarioZone(const QString &z);

    /// "Name" or "Name#k" (the k-th copy in that zone, in zone order): how a scenario file names a card. Empty if
    /// absent.
    QString refOf(int seat, const QString &zoneName, int cardId) const;

    /// The start state as scenario setup: both seats' hand, battlefield, graveyard, exile (ephemeral cards skipped).
    QJsonObject snapshotStart(const QString &card) const;

    /// Translates a command the probe is about to send into a scenario step; those with no verb are listed as skipped.
    void recordStep(int seat, const GameCommand &c);

    int probeCommandsFrom = 0;

    void classifyProbe();

    void runGame();

    /// A seat that has not conceded (a conceded player's zones are gone, so it cannot view a snapshot).
    int viewerSeat() const;

    int aliveCount() const;

    // ----- the bot -------------------------------------------------------------------------------------------------

    void playTurn(int turnIndex);

    void passTurn();

    void checkEliminations();

    void discardToSeven(int me);

    /// Answers every open prompt with the first legal choice. Any seat can be the responder.
    QHash<int, int> modeRotation;

    void answerPrompts();

    /// Mana sources the seat can tap right now, as (card id, ability index, letters it could add).
    struct Source
    {
        int id;
        QString produces; ///< "Any", one letter, or a Combo source's colour letters (chosen on tap)
    };

    QList<Source> sourcesOf(int me) const;

    struct Plan
    {
        QList<Source> taps;
        QStringList letters; ///< what each tap adds, in order
    };

    /// Assigns sources to the cost: coloured symbols first (specific sources before "Any"), then generic.
    bool planMana(const CardFacts &f, QList<Source> sources, Plan &plan) const;

    GameCommand moveCmd(int me, const char *from, const char *to, int cardId, const QString &face = {});

    void mainPhase(int me);

    QSet<int> skipped;
    QSet<int> refusedStack; ///< stack cards the server would not resolve ("resolve it by hand"): the probe stops
                            ///< re-resolving them
    int resolvingId = -1;   ///< the stack card the probe resolved last (what a prompt refusal belongs to)

    /// What a player does when the server says "resolve it by hand": move the stuck spells off the stack. True when the
    /// stack is empty.
    bool clearRefusedStack();

    /// X costs are planned only by the adversarial policy (max or min X); hybrid, Phyrexian etc. never.
    bool plannable(const CardFacts &f) const;

    /// Adversarial: every other seat gets priority and may answer with an instant, so spells stack up.
    void respondWithInstants(int active, int depth);

    bool castableNow(int me, Server_Card *card, const CardFacts &f);

    int resolveProbeBudget = 0; ///< --probe-card: resolves left to undo-probe in this step (a resolve with a prompt
                                ///< re-opens after each undo)
    QString castWhy;            ///< why the last cast() returned false (probe outcome classes)
    bool holdOnStack = false;   ///< card probe: cast() leaves the spell on the stack (a target for a counterspell)

    /// The card's script has an X that is only named in Pay Cost: "Count$xPaid" with no X in the mana cost.
    bool scriptPaysX(const QString &name) const;

    /// The first activated-ability line of @p name's script whose cost is exactly @p cost ("" if none).
    QString abilityLine(const QString &name, const QString &cost) const;

    /// The value of "Key$ value" on a script line ("" if absent).
    static QString lineParam(const QString &line, const QString &key);

    bool cast(int me, Server_Card *card, int depth = 0);

    int seatByPlayerId(int pid) const;

    /// An ability or trigger on the stack that needs a target before it can resolve: aims it, as a player would, at the
    /// first legal target (an opponent's card, then an opponent, then anything). False when the server lists no legal
    /// target.
    bool noLegalTarget = false; ///< the last drawArrowsFor: the server listed no legal target at all

    bool drawArrowsFor(int seat, int stackId);

    /// Resolves the stack top-down: offered triggers and spells, each by the player whose card it is.
    void resolveStack();

    void combat(int me);

    // ----- invariants ----------------------------------------------------------------------------------------------

    /// Cadence gate (--invariants): "every" checks after each command (parity once per phase), "turn" and "end" wait
    /// for checkpoint().
    void checkInvariants(bool parity);

    /// Called after each turn (@p endOfGame false) and once when the game stops (true).
    void checkpoint(bool endOfGame);

    void runInvariants(bool parity);

    static bool ephemeral(const Server_Card *card);

    /// Fails the run with a "<rule>|<text>" violation from game_invariants.h.
    bool failViolation(const QString &violation);

    /// Which cards differ from the seat's deck: "missing X (now B.table), extra Y in A.grave". Names first, so the
    /// ledger's 200-char signature carries them.
    QString conservationDiff(int seat) const;

    /// Invariant 2: every non-token card of an owner is in exactly one of that owner's zones, and the pointers agree.
    void checkConservation();

    /// Invariant 3: nothing off the battlefield keeps battlefield-only state.
    void checkLifecycle();

    /// Invariant 4: the reconnect snapshot each seat would get matches the live state and hides what it must.
    void checkParity();
};

} // namespace sim

#endif
