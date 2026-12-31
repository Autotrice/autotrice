#ifndef SERVER_PROMPT_H
#define SERVER_PROMPT_H

#include <QList>
#include <QString>
#include <QStringList>
#include <memory>

struct CostPayRequest;
namespace resolvepause
{
struct PausedResolve;
}
namespace gamestate
{
struct GameStateSnapshot;
}

/// One choice in a prompt. @c key identifies it independent of its position, so an answer
/// recorded earlier is checked against what the live board offers when the resolve is planned
/// again.
struct PromptOption
{
    QString key;
    QString label;
    int playerId = -1;
    QString zoneName = QString(); ///< PickCards: the zone the card is in, on playerId's side
    int cardId = -1;              ///< PickCards: the card
    int suggested = 0;            ///< Divide / PickAmounts: default amount offered for this option
    int max = 0;                  ///< PickAmounts: upper bound for this option's amount
    int minAmount = 0; ///< PickAmounts: lower bound for this option's amount (1 for a chosen target of a division)
    int weight = 0;    ///< PickMode with a budget: what one pick of this option counts (Charm Pawprint$)
    QString group = QString();
    /// Every field: undo snapshots compare prompts with it.
    bool operator==(const PromptOption &) const = default;
};

/// A question the resolver needs answered before it can continue (docs/forge-rules.md, "Prompt protocol").
struct PromptSpec
{
    enum Kind
    {
        Confirm = 0,
        PickPlayer = 1,
        PickCards = 2,
        PickMode = 3,
        PickText = 4,   ///< N1: answer is one typed card name (no options); nameFilter says which cards may be named
        Divide = 5,     ///< answer is one amount per option, in order: each >= min, together exactly total
        OrderCards = 6, ///< answer lists every option once, in the order wanted
        UnlessPay =
            7, ///< "pay or let the effect happen" (PROMPT-S6): options `pay` and `decline`, answered by responderId
        PickAmounts = 8, ///< answer is one amount per option, in order: each in [0, option.max], sum in [min, max]
    } kind = Confirm;
    int responderId = -1; ///< who answers; -1 is the caster
    /// CR 722.2: the player whose library is being searched under another player's control (Opposition Agent).
    /// While this question is open both that player and the responder (its controller, or whoever acts for the
    /// responder) see the full prompt and the searcher's view; the searcher still cannot answer. -1 on an ordinary
    /// question.
    int searchSearcherId = -1;
    bool valid = false; ///< set by PromptCursor when the resolver stopped to ask this
    QString text;
    int min = 1;
    int max = 1;
    int total = 0;           ///< Divide: the amount to divide
    int step = 0;            ///< how many questions were answered before this one
    bool charmMode = false;  ///< the question is a Charm spell's mode pick (MODES-AT-CAST asks it at cast time)
    bool repeatable = false; ///< PickMode: an option may be answered more than once (Charm CanRepeatModes$)
    int budget = 0; ///< PickMode: when above 0 the answered options' weights may not add up to more (Charm Pawprint$)
    /// A budget of zero still binds (WithTotalCMC$ 0 takes only cards of mana value 0): PickCards sets this with it.
    bool budgeted = false;
    /// True when the answered @p keys weigh no more than the budget (always true without one).
    [[nodiscard]] bool withinBudget(const QStringList &keys) const
    {
        if (budget <= 0 && !budgeted) {
            return true;
        }
        qint64 total = 0;
        for (const QString &key : keys) {
            for (const PromptOption &option : options) {
                if (option.key == key) {
                    total += option.weight;
                }
            }
        }
        return total <= budget;
    }
    QString nameFilter; ///< PickText: the `ValidCards$` filter the named card must pass (rules::nameFilterMatches)
    bool declinesOffer = false; ///< a target pick for an offered trigger: cancelling it declines the offer
    /// A hand shown when the question opens (RevealYouChoose / LookYouChoose): its owner, or -1 for none.
    int shownHandOf = -1;
    QList<int> shownCardIds; ///< the cards shown; empty is the whole hand
    bool shownToAll = false; ///< revealed to the table; otherwise only the responder looks
    /// The resolve counted cards inside a library (Count$ValidLibrary), so the numbers and the text may give that
    /// count away: only the responder gets them (Server_Game::fillPrompt).
    bool hidesAmounts = false;
    /// The source card is in a hidden zone (a card in hand): the prompt sent to the other players carries no
    /// card id or name (Server_Game::fillPrompt).
    bool hidesSource = false;
    /// Set when re-planning a condition that is no longer payable: consumes/validates a buffered answer if one
    /// exists, or returns true with empty keys without opening a new prompt if unanswered.
    bool noPromptIfUnanswered = false;
    QList<PromptOption> options;
    /// Every field: undo snapshots compare prompts with it.
    bool operator==(const PromptSpec &) const = default;
};

/// B1: a two-option prompt of @p kind (PickMode, UnlessPay, ...) answered by @p responderId. Labels default to the
/// keys.
inline PromptSpec twoOptionPrompt(PromptSpec::Kind kind,
                                  int responderId,
                                  const QString &question,
                                  const QString &firstKey,
                                  const QString &secondKey,
                                  const QString &firstLabel = QString(),
                                  const QString &secondLabel = QString())
{
    PromptSpec spec;
    spec.kind = kind;
    spec.responderId = responderId;
    spec.text = question;
    spec.options = {{firstKey, firstLabel.isEmpty() ? firstKey : firstLabel},
                    {secondKey, secondLabel.isEmpty() ? secondKey : secondLabel}};
    return spec;
}

/// B1: a yes/no Confirm prompt (option keys `yes` and `no`).
inline PromptSpec confirmPrompt(int responderId, const QString &question)
{
    return twoOptionPrompt(PromptSpec::Confirm, responderId, question, QStringLiteral("yes"), QStringLiteral("no"),
                           QStringLiteral("Yes"), QStringLiteral("No"));
}

/**
 * Feeds stored answers to the resolver. Planning asks the same questions in the same order every
 * time; an answer is accepted only if it still matches the freshly computed options, so a stale
 * answer (card moved, player left) refuses the resolve instead of acting on the wrong thing.
 */
class PromptCursor
{
public:
    explicit PromptCursor(QList<QStringList> storedAnswers = {}) : answers(std::move(storedAnswers))
    {
    }

    /// Returns true with the chosen option keys when @p spec was already answered. Otherwise
    /// returns false: either @ref needed is set (ask the player) or @ref refusal is (stale).
    bool ask(PromptSpec spec, QStringList &keys)
    {
        if (next < answers.size() && spec.kind == PromptSpec::Divide) {
            // One amount per option, each at least min, adding up to exactly total.
            const QStringList &stored = answers[next];
            qint64 sum = 0;
            bool ok = stored.size() == spec.options.size();
            for (const QString &amount : stored) {
                bool numeric = false;
                const int value = amount.toInt(&numeric);
                ok = ok && numeric && value >= spec.min && value <= spec.total - sum;
                if (ok) {
                    sum += value;
                }
            }
            if (!ok || sum != spec.total) {
                refusal = QStringLiteral("an earlier answer no longer fits the board; resolve it by hand");
                return false;
            }
            keys = stored;
            ++next;
            return true;
        }
        if (next < answers.size() && spec.kind == PromptSpec::PickText) {
            // N1: exactly one stored, non-empty key: the canonical face name.
            const QStringList &stored = answers[next];
            if (stored.size() != 1 || stored.first().trimmed().isEmpty()) {
                refusal = QStringLiteral("an earlier answer no longer fits the board; resolve it by hand");
                return false;
            }
            keys = stored;
            ++next;
            return true;
        }
        if (next < answers.size() && spec.kind == PromptSpec::PickAmounts) {
            // One amount per option, each in [0, option.max], sum in [spec.min, spec.max].
            const QStringList &stored = answers[next];
            qint64 sum = 0;
            bool ok = stored.size() == spec.options.size();
            for (int i = 0; ok && i < stored.size(); ++i) {
                bool numeric = false;
                const int value = stored[i].toInt(&numeric);
                ok = numeric && value >= spec.options[i].minAmount && value <= spec.options[i].max;
                if (ok) {
                    sum += value;
                }
            }
            if (!ok || sum < spec.min || sum > spec.max) {
                refusal = QStringLiteral("an earlier answer no longer fits the board; resolve it by hand");
                return false;
            }
            keys = stored;
            ++next;
            return true;
        }
        if (next < answers.size()) {
            const QStringList &stored = answers[next];
            QStringList seen;
            bool ok = stored.size() >= spec.min && stored.size() <= spec.max;
            for (const QString &key : stored) {
                bool found = false;
                for (const PromptOption &o : spec.options) {
                    found = found || o.key == key;
                }
                ok = ok && found && (spec.repeatable || !seen.contains(key));
                seen.append(key);
            }
            ok = ok && spec.withinBudget(stored);
            if (!ok) {
                refusal = QStringLiteral("an earlier answer no longer fits the board; resolve it by hand");
                return false;
            }
            keys = stored;
            ++next;
            return true;
        }
        if (spec.noPromptIfUnanswered) {
            keys.clear();
            return true;
        }
        spec.valid = true;
        spec.step = next;
        spec.hidesAmounts = spec.hidesAmounts || readLibraryCards;
        needed = spec;
        return false;
    }

    /// True when the next question is still unanswered (so asking it would stop the resolve).
    bool wouldAsk() const
    {
        return next >= answers.size();
    }

    /// The stored answer the next question would take, without taking it; null when none is stored.
    [[nodiscard]] const QStringList *peekNext() const
    {
        return next < answers.size() ? &answers.at(next) : nullptr;
    }

    /// True when buffered answers remain unused after an effect finished planning.
    bool hasUnusedAnswers() const
    {
        return next < answers.size();
    }

    PromptSpec needed;
    /// Set while planning once an amount counted cards inside a library: later questions hide their amounts.
    bool readLibraryCards = false;
    QString refusal;
    /// Out: the resolve was refused only because the player has not drawn a required target yet. They draw them and
    /// resolve again, so it is not an automation gap.
    bool missingTargets = false;
    /// In: stop before the question that reveals cards an earlier Draw link will draw, keeping the links before it.
    bool truncateAtReveal = false;
    /// Out: @ref needed is such a question (its options include cards about to be drawn).
    bool revealsDraw = false;
    /// Out: the resolve stopped at that question because @ref truncateAtReveal was set.
    bool truncated = false;
    /// MODES-AT-CAST: in: plan only, stop once the questions are known (nothing is applied even when none is needed).
    bool castProbe = false;
    /// F1-6: in: the resolve may run its first part and stop before its last Discard or Sacrifice (resolve_pause.h).
    bool canPause = false;
    /// F1-6: out: it did. The first part has happened, the spell is still on the stack and the pick is to be asked.
    std::shared_ptr<resolvepause::PausedResolve> paused;

private:
    QList<QStringList> answers;
    int next = 0;
};

/// A resolve waiting for its caster's answer. Nothing has changed on the board yet: every answer
/// re-plans the whole resolve, so cancel, timeout and leaving the game need no cleanup.
struct PendingResolve
{
    int promptId = 0;
    int casterId = -1;
    int cardId = -1;
    QString cardName;
    QString faceName;
    int responderId = -1;
    int resolvedById = -1; ///< OPPONENT-RESOLVES: who pressed Resolve when it wasn't the caster
    QList<QStringList> answers;
    PromptSpec spec;
    int deadline = 0; ///< Server_Game::secondsElapsed at which it times out
    /// PROMPT-AFTER: the question lists cards an earlier Draw link will draw. If it is cancelled, times out, goes
    /// stale or its players leave, the draw still happens and the rest of the spell is left for manual resolution.
    bool revealsDraw = false;
    /// F1-6: set when the resolve ran its first part and waits for its last pick: the board has changed, so closing the
    /// question unanswered must go through resolvepause::finishPausedResolve (revealsDraw is set to get it there).
    std::shared_ptr<resolvepause::PausedResolve> paused;
    /// The game as it was before the resolve command that opened this question: the record pushed on the answer keeps
    /// it as the state its delta starts from.
    std::shared_ptr<const gamestate::GameStateSnapshot> beforeCapture;
    /// ETB-COPY: the question is a card's enters-as-a-copy choice. casterId is the card's controller and cardId the
    /// card, which is on the battlefield, not the stack; the answer applies the copy (server_enter_copy.h).
    bool enterCopy = false;
    /// OPTIONAL-UNTAP: the question is whether a held permanent with "You may choose not to untap CARDNAME during your
    /// untap step" untaps now (PICK_MODE, options `untap` and `keep`). casterId is the controller, cardId the
    /// permanent. Cancelling or timing out untaps it.
    bool optionalUntap = false;
    /// KW-OPENING-HAND: the question is which cards with MayEffectFromOpeningHand (a Leyline) begin the game on the
    /// battlefield (PICK_CARDS from the hand, none is fine). casterId is the owner. cardId is the card when it is the
    /// only one. The other players see neither the cards nor how many there are.
    bool openingHand = false;
    /// With openingHand: the question is the mandatory exile of one card from the hand after a Gemstone Caverns came
    /// in (PICK_CARDS, exactly one, no cancel: an unanswered question exiles the first listed card).
    bool openingHandExile = false;
    /// PROMPT-S4b: with enterCopy, the question is a card's "as it enters, choose a type / color" (PICK_MODE) and the
    /// answer is stored on the card (server_enter_copy.cpp).
    bool enterChoice = false;
    /// T8-511: with enterCopy, the question is a permanent's "as it is turned face up" choice (or, #4783, "as this
    /// transforms", asked again through effecthandlers::planTransformLines with each answer): a morph form, an
    /// Aura's attach, a copy. The card is face up on the battlefield; the answer applies it and the TurnFaceUp
    /// event is offered after it (server_enter_copy.cpp).
    bool turnUpChoice = false;
    /// DEVOUR: with enterCopy, the question is a card's "sacrifice any number of other creatures as it enters"
    /// (PICK_CARDS, min 0, the controller's permanents the keyword allows); the answer sacrifices them and puts the
    /// counters.
    bool enterDevour = false;
    /// PAY-BEFORE: with enterCopy, the question is a card's "sacrifice <N> permanents as it enters or it goes to the
    /// graveyard" (PICK_CARDS, min 0); the answer sacrifices them and keeps the card only if it got N.
    bool enterPayBefore = false;
    /// BACKUP: with enterCopy, the question is a card's "put N +1/+1 counters on target creature" enters trigger
    /// (PICK_CARDS, one of the creatures it can target); the answer puts the counters and grants the Backup abilities.
    bool enterBackup = false;
    /// AURA-HOST (CR 303.4f): with enterCopy, an Aura entering without being cast chooses what it enchants
    /// (PICK_CARDS for a permanent, PICK_PLAYER for a Curse); the answer attaches it.
    bool enterAttachHost = false;
    /// REPL-ETB-TAP: positive when the question is a permanent's "pay N life or enter tapped" replacement (UNLESS_PAY).
    /// casterId is the controller and cardId is the permanent on the battlefield.
    int enterTapUnlessLife = 0;
    /// SNARL: the question is a permanent's "reveal a card from your hand or enter tapped" replacement (UNLESS_PAY, one
    /// `reveal:<hand card id>` option per matching hand card plus `decline`). casterId and cardId as above.
    bool enterTapUnlessReveal = false;
    /// ALT-COST-PICK: set when the question is the card or opponent pick of a spell's alternative cost; the request is
    /// the Command_PayCost that asked, paid again with the answer. casterId is the payer and cardId the spell on the
    /// stack.
    std::shared_ptr<CostPayRequest> altCostRequest;
    /// KW-CREW-COST (CR 702.122, 602.2b): non-negative when the question is the crew a Vehicle's Crew ability taps as
    /// its cost: the power N the chosen creatures must total. casterId is the activator, cardId the ability token on
    /// the stack and crewVehicleId the Vehicle. Cancelling, timing out or going stale takes the token off the stack
    /// again. KW-MADNESS (CR 702.35): the question is whether to cast a discarded card with madness from exile for its
    /// madness cost (UNLESS_PAY, options `pay` and `decline`). casterId is the owner and cardId the card in their
    /// exile. Declining, cancelling, timing out or going stale puts the card into the graveyard; paying puts it on the
    /// stack to be paid.
    bool madness = false;
    /// KW-MIRACLE (CR 702.94): the question is whether to reveal the first card drawn this turn and cast it for its
    /// miracle cost (UNLESS_PAY, options `pay` and `decline`; a split card lists its halves instead: PICK_MODE, options
    /// `pay:<face>` and `decline`). casterId is the drawer and cardId the card in their hand; miracleKeyword is the
    /// `Miracle:<cost>` it had when asked. Declining, cancelling or timing out leaves it in hand.
    bool miracle = false;
    QString miracleKeyword;
    int crewNeeded = -1;
    int crewVehicleId = -1;
    /// MODES-AT-CAST: the question is a choice made as part of casting the spell (CR 601.2b), asked after it went onto
    /// the stack. cardId is the spell and casterId its caster. The answer is stored on the spell; nothing resolves.
    /// Named generically so X and kicker can move into it later.
    enum CastChoice
    {
        NoCastChoice = 0,
        CastModes = 1,
        /// 17b: which `K:AlternateAdditionalCost` option to pay (PICK_MODE, one option per cost field, keyed by
        /// index). Asked first; answering it reopens the question for the modes.
        CastExtraCost = 2,
        /// ANNOUNCED-NUMBER / ANNOUNCED-COST: a number (`AnnounceType$ ChooseNumber`) or how often an additional cost
        /// is paid (`K:AnnouncedCost`). One question each, asked before the modes.
        CastNumber = 3,
    } castChoice = NoCastChoice;
    /// Every field, for undo snapshots. The shared pointers (paused, beforeCapture, altCostRequest) compare by address:
    /// each is built once and then only replaced, never edited in place.
    bool operator==(const PendingResolve &) const = default;
};

#endif
