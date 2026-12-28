#ifndef COCKATRICE_EFFECTS_BID_LIFE_EXPAND_H
#define COCKATRICE_EFFECTS_BID_LIFE_EXPAND_H

// BID-LIFE: "each player may bid life" (Illicit Auction, Pain's Reward). Expanded while the resolver plans the chain,
// like Vote (vote_expand.h): every bid is a prompt answer, so planning again replays the same answers and nothing is
// stored.
//
// The caster opens the bidding with `StartBidding$` (a number, or `Any`: the caster names it) and is the high bidder.
// Going on in turn order, each other player either tops the high bid (any whole number above it) or passes (answer 0).
// A bid isn't limited by the bidder's life total: the life is lost when the effect resolves, not paid when bidding
// (the rulings of Pain's Reward and Illicit Auction), so even a player at 0 life may bid. The bidding ends when
// everyone but the high bidder has passed in a row. The high bidder is then the resolve's remembered player and the
// high bid is `Count$ChosenNumber`, so `BidSubAbility$` (LoseLife Defined$ Remembered | LifeAmount$ X, ...) is spliced
// in after the bid link. The link itself stays in the chain (a marker handled by BidLifeHandler, which changes
// nothing) so a ValidTgts$ of the bid is still drawn and read by the spliced links. `OtherBidder$` is not read here:
// the support side refuses it (the bidding is asked before targets are chosen).

#include "../effect_handler.h"
#include "../server_card.h"
#include "../server_cardzone.h"
#include "../server_game.h"
#include "../server_gap_recorder.h"
#include "../server_player.h"
#include "../server_prompt.h"
#include "vote_expand.h"

#include <QList>
#include <QString>
#include <QStringList>
#include <libcockatrice/rules/card_script.h>

namespace bidlifeexpand
{

/// The most a prompt takes as one bid (life isn't a cap, but the prompt needs a bound).
constexpr int kMaxBid = 999999;

class BidLifeHandler : public EffectHandler
{
public:
    [[nodiscard]] QString family() const override
    {
        return QStringLiteral("BidLife");
    }
    [[nodiscard]] QStringList apis() const override
    {
        return {QStringLiteral("BidLife")};
    }
    QString plan(const rules::ScriptAbility &, const EffectPlanContext &, EffectPlan &out) const override
    {
        out.counts = false; // the bidding was settled while the chain was expanded; the spliced links do the rest
        return {};
    }
    QString checkUndo(Server_Game *, const ResolveUndoStep &) const override
    {
        return {}; // the marker writes no undo step
    }
    void undo(Server_Game *, const ResolveUndoStep &, GameEventStorage &) const override
    {
    }
};

inline void ensureHandler()
{
    static bool done = false;
    if (done) {
        return;
    }
    done = true;
    EffectHandlerRegistry &registry = EffectHandlerRegistry::instance();
    if (!registry.find(QStringLiteral("BidLife"))) {
        registry.add(std::make_shared<BidLifeHandler>());
    }
}

/// Expands @p link when it is a BidLife: asks the bids, appends the marker link to @p chain, hands the winner and the
/// winning bid to @p remember and splices BidSubAbility$ through @p spliceLink. Returns false (doing nothing) for any
/// other API. With @p targetsGone (the link's target is already gone or has no arrow, so the effect will fizzle at
/// resolve, CR 608.2b) nobody is asked: only the marker is appended and nothing is remembered or spliced.
template <typename Ask, typename Splice, typename Remember>
bool expand(const rules::ScriptAbility &link,
            const rules::CardFace &face,
            Server_Player *caster,
            const QList<Server_Player *> &players,
            QList<rules::ScriptAbility> &chain,
            Ask &&ask,
            Splice &&spliceLink,
            Remember &&remember,
            bool targetsGone,
            bool &halted,
            QString &refusal)
{
    if (link.api != QLatin1String("BidLife")) {
        return false;
    }
    ensureHandler();
    if (targetsGone) {
        chain.append(link);
        return true;
    }
    const auto refuse = [&](const QString &why) {
        halted = true;
        refusal = why;
        gaplog::noteResolveGap(caster->getGame(), QStringLiteral("refused:resolve"), face.name, {}, link.api, why,
                               QStringLiteral("resolve"));
        return true;
    };
    const rules::ScriptAbility sub =
        rules::ScriptAbility::parse(face.svars.value(link.param(QStringLiteral("BidSubAbility")).trimmed()));
    if (!sub.isValid()) {
        return refuse(QStringLiteral("this bidding's result effect can't be read; resolve it by hand"));
    }
    if (link.has(QStringLiteral("OtherBidder"))) {
        return refuse(QStringLiteral("the bidders of this effect can't be read; resolve it by hand"));
    }
    const QList<Server_Player *> bidders = voteexpand::votersFrom(caster, players);
    if (bidders.size() < 1 || bidders.first() != caster) {
        return refuse(QStringLiteral("the bidders can't be listed; resolve the bidding by hand"));
    }
    const auto amountPrompt = [&](Server_Player *who, int max, const QString &text) {
        PromptSpec spec;
        spec.kind = PromptSpec::PickAmounts;
        spec.responderId = who->getPlayerId();
        spec.min = 0;
        spec.max = max;
        spec.text = text;
        PromptOption option;
        option.key = QStringLiteral("bid");
        option.label = QStringLiteral("Life to bid");
        option.max = max;
        spec.options.append(option);
        return spec;
    };

    // The opening bid (no StartBidding$ opens at 0, as Illicit Auction's text does).
    int highBid = 0;
    const QString start = link.param(QStringLiteral("StartBidding")).trimmed();
    QStringList keys;
    if (start.compare(QLatin1String("Any"), Qt::CaseInsensitive) == 0) {
        const int max = kMaxBid;
        if (!ask(amountPrompt(caster, max, QStringLiteral("Start the bidding with a bid of how much life?")), keys)) {
            return true;
        }
        bool ok = false;
        highBid = keys.value(0).toInt(&ok);
        if (!ok || keys.size() != 1 || highBid < 0 || highBid > max) {
            return refuse(QStringLiteral("the opening bid is not a number you can bid; resolve it by hand"));
        }
    } else if (!start.isEmpty()) {
        bool ok = false;
        highBid = start.toInt(&ok);
        if (!ok || highBid < 0) {
            return refuse(QStringLiteral("the opening bid can't be read; resolve the bidding by hand"));
        }
    }
    int high = 0; // index in bidders of the high bidder
    int passes = 0;
    int turn = 0;
    // Each full pass without a new bid ends it; a new bid is strictly higher and bounded by kMaxBid, so it ends.
    while (passes < bidders.size() - 1) {
        turn = (turn + 1) % bidders.size();
        Server_Player *bidder = bidders.at(turn);
        if (turn == high) {
            break;
        }
        if (highBid >= kMaxBid) {
            ++passes; // nothing higher can be named
            continue;
        }
        const QString text = QStringLiteral("%1 holds the high bid of %2 life. Bid more life to top it, or 0 to pass.")
                                 .arg(bidders.at(high)->getPlayerName())
                                 .arg(highBid);
        if (!ask(amountPrompt(bidder, kMaxBid, text), keys)) {
            return true;
        }
        bool ok = false;
        const int bid = keys.value(0).toInt(&ok);
        if (!ok || keys.size() != 1 || bid < 0 || bid > kMaxBid || (bid != 0 && bid <= highBid)) {
            return refuse(QStringLiteral("that bid doesn't top the high bid; resolve the bidding by hand"));
        }
        if (bid == 0) {
            ++passes;
        } else {
            highBid = bid;
            high = turn;
            passes = 0;
        }
    }
    rules::ScriptAbility bid = link;
    bid.params.append(
        {QStringLiteral("BidResult"), QStringLiteral("%1:%2").arg(bidders.at(high)->getPlayerId()).arg(highBid)});
    chain.append(bid);
    remember(bidders.at(high), highBid);
    spliceLink(sub);
    return true;
}

} // namespace bidlifeexpand

#endif
