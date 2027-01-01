#ifndef SERVER_ENTER_EVENT_H
#define SERVER_ENTER_EVENT_H

#include "copy_origin_ptr.h"
#include "server_prompt.h"
#include "server_trigger_offers.h"

#include <QMap>
#include <QPointer>
#include <QSet>
#include <QString>
#include <QStringList>
#include <functional>
#include <optional>
#include <utility>

class GameEventStorage;
class Server_AbstractPlayer;
class Server_Card;
class Server_Game;
class Server_Player;
struct ResolveRecord;
struct ResolveUndoStep;

namespace rules
{
struct CardFace;
class CardScriptLibrary;
struct EtbChooseSpec;
struct EtbCopySpec;
} // namespace rules

/**
 * S4-3: The evaluated enter-the-battlefield replacement plan for one entering permanent or token (CR 614.12, 616.1).
 * Persists across iterative CR 616.1c/d -> 616.1e -> 616.1f prompt steps inside EnterPromptQueue so used replacement
 * lines apply at most once (CR 614.5) and re-evaluation runs against the updated copied or transformed profile.
 */
struct EnterPlan
{
    QPointer<QObject> card; ///< Server_Card *; checked against zoneChanges
    int zoneChanges = -1;
    bool token = false;
    bool etbResetDone = false;
    bool sacrificeAllPending = false;
    bool coinFlipPending = false; ///< "as this enters, flip a coin": flipped by commitPreMove

    // Arrival state captured once before ETB replacements inspect or mutate the permanent.
    bool effectTapped = false; ///< Tapped on arrival by effect (Tapped$, TokenTapped$, Attacking$) or IntoPlayTapped$
    bool manualTapped = false; ///< Player dragged the card tapped in manual moveCard
    QMap<QString, int> effectCounters; ///< Initial counters present on arrival (e.g. WithCounters$)

    // CR 616.1c / 616.1d profile evolution
    int copyCount = 0;       ///< Number of enters-as-a-copy applications completed on this entry
    bool backFaceUp = false; ///< CR 616.1d: entered with back face up (!activeFace.isEmpty())

    // CR 614.5: replacement abilities already applied or decided for this enter event
    QSet<QString> usedLines;
    QString pendingLineKey;      ///< Line key corresponding to the currently open prompt
    bool manualFallback = false; ///< Mandatory copy/choice timed out or was cancelled and stays manual
    /// With @ref manualFallback: only the choice was refused, so an Aura is still asked what it enchants (CR 303.4f).
    bool onlyHostLeft = false;
    bool copyManualFallback = false; ///< Unreadable/blocked Copy leaves the final copied profile unknown

    // Tap/untap outcome decided via F2-6 orderReplacements
    bool tapDecided = false;
    bool finalTapped = false;
    bool doesntUntap = false;
    bool untappedGapRecorded = false;
    /// S2a2: EffectStatics whose once-only enter line (a tap body with a self-exile tail) applied, retired on commit.
    QList<int> retireEffectIds;

    // Pre-move S4-4 planned decisions committed atomically once the card/Batch lands on TABLE
    struct DevourChoice
    {
        QList<QPointer<QObject>> targets;
        int perCreature = 1;
        bool reveal = false; ///< Amplify: @ref targets are hand cards to reveal, not permanents to sacrifice
    };
    struct DeferredNotice
    {
        QString reason;
        QString what;
        QString gapBucket;
    };
    QString initialFace;
    QString tokenScript;
    QString displayName;
    bool faceDown = false;
    /// What it enters as a copy of, with the exceptions of the line it used on top (CR 707.9). Null: as itself.
    CopyOriginPtr copied;
    QList<int> effectCopyRetireIds; ///< One-shot enter-as-a-copy Effects this entry used (retired once per batch)
    QList<QPair<bool, QString>> chosenValues;
    int enterControllerId = -1; ///< an "enters under the control of an opponent of your choice" line chose this player
    int chosenPlayerId = -1;    ///< an "as it enters, choose a player" line was answered with this player
    QString chosenBranch;       ///< KW-RIOT: the key of the counter-or-haste branch the enter choice was answered with
    std::optional<int> chosenNumber; ///< t8-742: the number named as it enters
    bool chosenNumberSecret = false;
    QString chosenParity;            ///< t8-765: "Odd" or "Even" as chosen as it enters
    QString chosenMode;              ///< the named mode chosen as it enters (`ChosenMode<Name>`)
    QString chosenName;              ///< N3: the card name an "as it enters, choose a card name" line was answered with
    bool exileAsItEnters = false;    ///< an "as this enters, exile a card from your graveyard" line was planned
    QPointer<QObject> exileChosen;   ///< Server_Card * to exile; null when nothing qualified
    int exileChosenZoneChanges = -1; ///< checked against the card when the plan is committed
    QList<DevourChoice> devourChoices;
    int payLifeTotal = 0;
    QList<QPointer<QObject>> revealCards;
    QList<DeferredNotice> deferredNotices;
    bool deferUntappedGap = false;

    static EnterPlan fromEvent(const Server_Game *game, const TriggerEvent &event);
};

/// S4-4: Input descriptor for a permanent or token about to enter TABLE via an automated resolve.
struct PreMoveEnterItem
{
    Server_Card *card = nullptr;         ///< Moving card; nullptr for a not-yet-created token
    Server_Player *controller = nullptr; ///< Controller on TABLE
    QString initialFace;                 ///< Chosen active face on entry (e.g. Transformed$ True), empty if default
    QString tokenScript;                 ///< Script name when creating a token (card == nullptr)
    QString tokenChosenType;             ///< `TokenTypes$ ChosenType`: the creature type the token gets, else empty
    QString tokenChosenColor;            ///< `TokenColors$ ChosenColor`: the colour letter the token gets, else empty
    QString displayName;                 ///< Display name for prompts
    bool token = false;
    bool faceDown = false;
    bool effectTapped = false;
    /// True only for a route that puts the card on `EnterPlan::enterControllerId`'s battlefield (the resolving
    /// permanent spell); any other route is refused for an "enters under an opponent's control" line.
    bool honoursEnterControl = false;
    QMap<QString, int> effectCounters;
};

/**
 * S4-3: Evaluates and commits EnterPlan replacements for cards entering the battlefield in a batch
 * (CR 616.1a-g, CR 614.12).
 */
class EnterBatch
{
public:
    /// Key suffix identifying the permanent's current profile and copy generation for CR 614.5 usedLines tracking.
    static QString profileKey(const rules::CardFace &face, const EnterPlan &plan);

    /// CR 616.1c (Copy) -> CR 616.1d (back-face-up) -> CR 616.1e (ChooseColor/Type, Devour): returns the next
    /// interactive copy/choice/devour prompt not yet in @p plan.usedLines against the current face, or nullopt.
    static std::optional<PendingResolve> evaluateCopyOrChoiceOrDevour(Server_Game *game,
                                                                      const rules::CardScriptLibrary &library,
                                                                      Server_Player *controller,
                                                                      Server_Card *card,
                                                                      EnterPlan &plan,
                                                                      GameEventStorage &ges);

    /// F2-6 / CR 616.1e tap/untap ordering via effectsupport::orderReplacements over effectTapped, SelfEntersTapped,
    /// SelfDoesntUntap, EntersTappedLine, and EntersUntappedLine. Returns an UnlessPayLife or UnlessReveal prompt if
    /// a choice is needed, or nullopt with @p plan.finalTapped / tapDecided / doesntUntap settled.
    static std::optional<PendingResolve> evaluateTapAndUntap(Server_Game *game,
                                                             const rules::CardScriptLibrary &library,
                                                             Server_Player *controller,
                                                             Server_Card *card,
                                                             const rules::CardFace &face,
                                                             const QSet<const Server_Card *> &enteringSet,
                                                             EnterPlan &plan,
                                                             GameEventStorage &ges);

    /// Executes the non-interactive CR 616.1e replacements (final tap/untap state, SelfDoesntUntap, PW-LOYALTY,
    /// ETB counters, prepared, RememberedEntersWithCounters, vivid/depletion counters) not yet recorded in
    /// @p plan.usedLines. @p undoSteps records all of it; a caller that records the counters, tap and prepared state
    /// itself passes @p buffUndoSteps, which takes only the die-roll base P/T buff (see applyEtbCounters).
    static void applyNonInteractive(Server_Game *game,
                                    const rules::CardScriptLibrary &library,
                                    Server_Player *controller,
                                    Server_Card *card,
                                    EnterPlan &plan,
                                    const QSet<const Server_Card *> &enteringSet,
                                    GameEventStorage &ges,
                                    QList<ResolveUndoStep> *undoSteps = nullptr,
                                    QList<ResolveUndoStep> *buffUndoSteps = nullptr);

    using AskFn = std::function<bool(const PromptSpec &spec, QStringList &keys)>;

    /// S4-4: Plans CR 616.1a-g entry replacements for @p items BEFORE moving any card or creating any token.
    /// Returns false when @p ask stopped on an open prompt or a buffered answer became stale.
    /// @p alreadyUsedEffectCopies are the one-shot enter-as-a-copy Effects an earlier enter batch of this resolve
    /// already used; this batch leaves them out. The Effects this batch uses are added to @p usedEffectCopiesOut.
    static bool planPreMove(Server_Game *game,
                            const rules::CardScriptLibrary &library,
                            const QList<PreMoveEnterItem> &items,
                            const AskFn &ask,
                            QList<EnterPlan> &outPlans,
                            const QSet<const Server_Card *> &excludedFromBoard = {},
                            QString *errorOut = nullptr,
                            const QSet<int> *alreadyUsedEffectCopies = nullptr,
                            QSet<int> *usedEffectCopiesOut = nullptr);

    /// The mana cost @p item has once it entered as @p plan says (CR 707.2: a copy has the copied one), in Forge form,
    /// `no cost` when it has none. Nothing when the plan leaves open what it enters as.
    static std::optional<QString> plannedManaCost(Server_Game *game,
                                                  const rules::CardScriptLibrary &library,
                                                  const PreMoveEnterItem &item,
                                                  const EnterPlan &plan);

    /// S4-4: Commits pre-planned @p plans for @p committedCards into one undo unit and marks their Entered events
    /// already replaced so post-move EnterBatch::run leaves them untouched.
    static void commitPreMove(Server_Game *game,
                              const rules::CardScriptLibrary &library,
                              const QList<Server_Card *> &committedCards,
                              const QList<Server_Player *> &controllers,
                              QList<EnterPlan> &plans,
                              GameEventStorage &ges,
                              QList<ResolveUndoStep> &undoSteps,
                              ResolveRecord *recordOut = nullptr);

    /// True when @p card's printed face enters under the control of an opponent of its caster's choice. A copy of it
    /// would be on the table before that choice could be made (CR 614.12), so it is never offered as a copy source.
    static bool entersUnderChosenControl(const rules::CardScriptLibrary &library, const Server_Card *card);

    /// True when @p face carries an "enters under the control of an opponent of your choice" replacement.
    static bool faceEntersUnderChosenControl(const rules::CardFace &face);

    /// True (after a refusal notice) when a token made from @p name / @p tokenScript would enter the battlefield under
    /// that line: token creation has no planned enter to choose an opponent for, so it is refused before it exists.
    /// @p source is the token card being made (for its id/name in the notice), or null when it does not exist yet.
    /// False (nothing refused) when automation is off, because players then make tokens by hand.
    static bool refuseUnhonourableTokenEntry(Server_Game *game,
                                             Server_AbstractPlayer *creator,
                                             const Server_Card *source,
                                             const QString &name,
                                             const QString &tokenScript,
                                             GameEventStorage &ges);

    /// True (after a refusal notice) when @p card would enter by a plain move under an "enters under an opponent's
    /// control of your choice" line: such a move cannot put it on the chosen player's battlefield, so it must not move
    /// at all. The one decision every battlefield-entering move asks; it is false (nothing refused) when the game's
    /// automate-card-effects setting is off, because the players then move cards by hand and the server does not
    /// interfere.
    static bool refuseUnhonourableHandEntry(Server_Game *game,
                                            Server_AbstractPlayer *mover,
                                            const Server_Card *card,
                                            GameEventStorage &ges);

    /// Refreshes last-known facts in TurnHistory for an entering token after Copy/transform settles.
    static void
    refreshTokenHistory(Server_Game *game, const rules::CardScriptLibrary &library, const Server_Card *token);

    /// Evaluates every unreplaced Entered event in the current command: holds any permanent needing a prompt into
    /// @p game->getEnterPrompts(), and applies non-interactive replacements to the rest.
    /// When @p copiesOnly is true (offerEnterCopies phase), holds cards needing Copy/Choose/Devour and leaves the
    /// remaining cards for applyEnterReplacements.
    static void run(Server_Game *game, GameEventStorage &ges, bool copiesOnly);
};

#endif
