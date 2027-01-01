// PeekAndReveal: the resolve side. The support side is libcockatrice/rules/effects/peek_reveal.cpp.
// The caster looks at the top N cards of each library Defined$ names (default their own) through the prompt protocol
// (the card names go only to the responder, as for Scry and Dig) and/or reveals them to everyone in a notice; either
// way the cards stay where they are. With RevealValid$ only the matching cards are revealed, and RevealOptional$ asks
// the caster first. The cards can be remembered for the links after it. Planning reads the library and changes nothing.

#include "../effect_handler.h"
#include "../effect_support_board_eval.h"
#include "../server_card.h"
#include "../server_cardzone.h"
#include "../server_game.h"
#include "../server_gap_recorder.h"
#include "../server_player.h"
#include "../server_rules_support.h"
#include "choice_handlers.h"

#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/effect_limits.h>
#include <libcockatrice/rules/link_specs/peek_reveal_link_spec.h>
#include <libcockatrice/rules/valid_selector.h>
#include <libcockatrice/utility/zone_names.h>

using effecthandlers::findLivePlayer;
using effecthandlers::nameOf;

namespace
{

const QString kFamily = QStringLiteral("PeekAndReveal");
using rules::kMaxPeek;
/// A computed amount may name a whole library (`TargetedPlayer$CardsInLibrary`, Mindblaze), which is far more than
/// the literal cap; a computed peek still stops at a sane bound.
constexpr int kMaxComputedPeek = 250;

class PeekRevealEffect : public PlannedEffect
{
public:
    PeekRevealEffect(Server_Player *_caster, int _count, QString _what, QString _spellName)
        : caster(_caster), count(_count), what(std::move(_what)), spellName(std::move(_spellName))
    {
    }

    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &) override
    {
        // Nothing moves, so there is nothing to undo; the notice is the whole effect.
        Event_GameLogNotice notice;
        notice.set_notice_type(Event_GameLogNotice::LIBRARY_LOOKED);
        notice.set_card_name(spellName.toStdString());
        notice.set_zone_name(ZoneNames::DECK);
        notice.set_value(count);
        notice.set_reason(what.toStdString());
        ges.enqueueGameEvent(notice, caster->getPlayerId());
    }

private:
    Server_Player *caster;
    int count;
    QString what;
    QString spellName;
};

class PeekRevealHandler : public EffectHandler
{
public:
    QString family() const override
    {
        return kFamily;
    }

    QStringList apis() const override
    {
        return {QStringLiteral("PeekAndReveal")};
    }

    /// T8-474: plan() looks at or reveals from every arrowed player's library ("two target players each reveal
    /// the top card of their library").
    bool multipleTargets() const override
    {
        return true;
    }

    QString plan(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &out) const override
    {
        // PeekAmount$ is a number, or an amount worked out now (`X`, `Count$...`). One that can't be read is refused:
        // unknown is never 0. A count that comes to 0 or less looks at nothing.
        int amount = 1;
        bool computedAmount = false;
        if (rules::PeekRevealLinkSpec(link).hasPeekAmount()) {
            const auto read = effectsupport::readAmount(link, QStringLiteral("PeekAmount"), ctx);
            if (!read) {
                return QStringLiteral("PeekAndReveal needs a number of cards the server can read; resolve it by "
                                      "hand");
            }
            amount = read->value;
            computedAmount = read->computed;
            if (computedAmount && amount <= 0) {
                return {}; // looking at no cards changes and shows nothing
            }
        }
        const int limit = computedAmount ? kMaxComputedPeek : kMaxPeek;
        if (amount < 1 || amount > limit) {
            return QStringLiteral("PeekAndReveal needs a number of cards from 1 to %1; resolve it by hand").arg(limit);
        }
        if (!ctx.caster) {
            return QStringLiteral("the caster's library is unavailable");
        }
        // Defined$ names the players whose libraries are looked at; without it, the target is the one player
        // (several arrows name several players). ACTING-PLAYER: Defined$ wins over the arrow when it names players
        // (Phyrexian Portal looks at the caster's library, the target only looks; Keen Duelist names the target
        // and the caster).
        const bool hasTarget = rules::PeekRevealLinkSpec(link).hasValidTgts();
        const QString defined = rules::PeekRevealLinkSpec(link).defined().trimmed();
        if (hasTarget && !ctx.targeted && defined.isEmpty()) {
            return QStringLiteral("PeekAndReveal needs a player target; resolve it by hand");
        }
        QList<Server_Player *> players;
        if (!defined.isEmpty()) {
            if (defined == QLatin1String("You")) {
                players.append(ctx.caster);
            } else if (ctx.definedPlayers) {
                players = ctx.definedPlayers(defined);
            }
        } else if (hasTarget) {
            if (!ctx.targeted || ctx.targets.isEmpty()) {
                return QStringLiteral("PeekAndReveal needs a player target; resolve it by hand");
            }
            for (const EffectTarget &each : ctx.targets) {
                if (!each.player) {
                    return QStringLiteral("PeekAndReveal needs a player target; resolve it by hand");
                }
                players.append(each.player);
            }
        } else {
            players.append(ctx.caster);
        }
        if (players.isEmpty()) {
            const QString reason =
                QStringLiteral("PeekAndReveal names no player the server can find; resolve it by hand");
            gaplog::noteResolveGap(ctx.game, QStringLiteral("refused:resolve"), nameOf(ctx.spell), {}, link.api, reason,
                                   QStringLiteral("resolve"));
            return reason;
        }
        const bool peek = !link.flag(QStringLiteral("NoPeek"));
        const bool reveal = !link.flag(QStringLiteral("NoReveal"));
        const bool optional = reveal && link.flag(QStringLiteral("RevealOptional"));
        if (optional && (players.size() != 1 || players.first() != ctx.caster)) {
            return QStringLiteral("an optional reveal from another player's library; resolve it by hand");
        }
        // Forge remembers the looked-at cards even when they are not shown (NoPeek$): later links read them.
        const bool rememberPeeked = link.flag(QStringLiteral("RememberPeeked"));
        const bool rememberRevealed = reveal && link.flag(QStringLiteral("RememberRevealed"));
        if ((rememberPeeked || rememberRevealed) && !ctx.remembered) {
            return QStringLiteral("this effect remembers cards and has nowhere to keep them; resolve it by hand");
        }
        // ImprintRevealed$ keeps the revealed cards on the source permanent, or in this resolve's memory when the
        // source is a spell (no permanent to keep them on).
        const bool imprintRevealed = reveal && link.flag(QStringLiteral("ImprintRevealed"));
        const bool sourceOnTable = ctx.sourcePermanent && ctx.sourcePermanent->getZone() &&
                                   ctx.sourcePermanent->getZone()->getName() == ZoneNames::TABLE;
        if (imprintRevealed && !ctx.remembered) {
            return QStringLiteral("this imprints cards and has nowhere to keep them; resolve it by hand");
        }
        // Kept back until every prompt is answered: an unanswered one stops planning with nothing recorded.
        QList<Server_Card *> toRemember;
        QList<Server_Card *> toImprint;
        QList<std::shared_ptr<PlannedEffect>> effects;
        for (Server_Player *p : players) {
            Server_CardZone *deck = p->getZones().value(ZoneNames::DECK);
            if (!deck) {
                return QStringLiteral("%1's library is unavailable").arg(p->getPlayerName());
            }
            const bool own = p == ctx.caster;
            const int n = qMin(amount, int(deck->getCards().size()));
            const QList<Server_Card *> looked = deck->getCards().mid(0, n);
            QList<Server_Card *> revealed = reveal ? looked : QList<Server_Card *>();
            if (const QString why = filterRevealed(link, ctx, own, revealed); !why.isEmpty()) {
                return why;
            }
            // "Each player reveals" needs no private look first: the notice shows everyone the same cards.
            const bool publicAnyway = (hasTarget || (!defined.isEmpty() && defined != QLatin1String("You"))) &&
                                      reveal && !optional && revealed.size() == looked.size();
            if (peek && n > 0 && !publicAnyway) {
                PromptSpec spec;
                spec.kind = PromptSpec::PickCards;
                spec.responderId = ctx.caster->getPlayerId();
                spec.min = 0;
                spec.max = 0;
                spec.text = QStringLiteral("Look at the top %1 card(s) of %2 library. Nothing is moved.")
                                .arg(n)
                                .arg(own ? QStringLiteral("your") : QStringLiteral("%1's").arg(p->getPlayerName()));
                for (int i = 0; i < looked.size(); ++i) {
                    PromptOption o;
                    o.key = QStringLiteral("c%1").arg(looked[i]->getId());
                    o.label = looked[i]->getName();
                    o.playerId = p->getPlayerId();
                    o.zoneName = ZoneNames::DECK;
                    o.cardId = i; // the prompt looks cards up in the hidden library by position
                    spec.options.append(o);
                }
                QStringList keys;
                if (!ctx.ask(spec, keys)) {
                    return {};
                }
            }
            if (optional && n > 0) {
                // Asked even when nothing matches, so the others can't tell from the question what is on top. A
                // caster who saw the cards is only offered a reveal that would show something; one who didn't is not
                // told.
                PromptSpec confirm;
                confirm.kind = PromptSpec::Confirm;
                confirm.responderId = ctx.caster->getPlayerId();
                confirm.text = QStringLiteral("Reveal from the top of your library?");
                confirm.hidesAmounts = peek; // the number of options would tell the others whether a card matches
                if (!peek || !revealed.isEmpty()) {
                    confirm.options.append({QStringLiteral("yes"), QStringLiteral("Reveal")});
                }
                confirm.options.append({QStringLiteral("no"), QStringLiteral("Don't reveal")});
                QStringList answer;
                if (!ctx.ask(confirm, answer)) {
                    return {};
                }
                if (answer.value(0) != QLatin1String("yes")) {
                    revealed.clear();
                }
            }
            if (rememberPeeked || rememberRevealed) {
                toRemember.append(rememberPeeked ? looked : revealed);
            }
            if (imprintRevealed) {
                toImprint.append(revealed);
            }
            QString what = QStringLiteral("looked at the top %1 card(s)").arg(n);
            if (!own) {
                what += QStringLiteral(" of %1's library").arg(p->getPlayerName());
            }
            if (reveal) {
                QStringList names;
                for (const Server_Card *c : revealed) {
                    names.append(c->getName());
                }
                what = names.isEmpty() ? QStringLiteral("revealed nothing")
                                       : QStringLiteral("revealed %1").arg(names.join(QStringLiteral(", ")));
                if (!own) {
                    what += QStringLiteral(" from %1's library").arg(p->getPlayerName());
                }
            }
            effects.append(std::make_shared<PeekRevealEffect>(ctx.caster, n, what, nameOf(ctx.spell)));
        }
        if (rememberPeeked || rememberRevealed) {
            ctx.remembered->cards.append(toRemember);
            ctx.remembered->produced = true;
        }
        out.effects.append(effects);
        if (imprintRevealed) {
            ctx.remembered->imprintedProduced = true; // a gate on the imprinted cards reads "none" rather than refusing
        }
        if (imprintRevealed && !toImprint.isEmpty()) {
            ctx.remembered->imprinted.append(toImprint);
            if (sourceOnTable) {
                out.effects.append(effecthandlers::makeImprintEffect(ctx.sourcePermanent, toImprint));
            }
        }
        return {};
    }

    /// Cuts @p revealed down to the cards that match RevealValid$; a refusal when a card can't be judged.
    static QString filterRevealed(const rules::ScriptAbility &link,
                                  const EffectPlanContext &ctx,
                                  bool own,
                                  QList<Server_Card *> &revealed)
    {
        const rules::PeekRevealLinkSpec linkSpec{link};
        const QString valid = linkSpec.revealValid().trimmed();
        if (revealed.isEmpty() || valid.isEmpty()) {
            return {};
        }
        const rules::ValidSelector selector = rules::ValidSelector::parse(valid);
        if (!ctx.library || !selector.unsupported.isEmpty()) {
            return QStringLiteral("the server can't check which cards are %1; resolve it by hand").arg(valid);
        }
        QList<Server_Card *> matching;
        for (Server_Card *c : revealed) {
            rules::CardFacts facts = serverrules::factsOf(*ctx.library, c, own, false, false, ctx.sourcePermanent);
            facts.ownerKnown = true; // a library is its owner's
            facts.youOwn = own;
            const rules::Match m = selector.matches(facts);
            if (m == rules::Match::Unknown) {
                // The message is public: it must not name the hidden card.
                return QStringLiteral("can't tell whether a card there is %1; resolve it by hand").arg(valid);
            }
            if (m == rules::Match::Yes) {
                matching.append(c);
            }
        }
        revealed = matching;
        return {};
    }

    QString checkUndo(Server_Game *, const ResolveUndoStep &) const override
    {
        return {};
    }

    void undo(Server_Game *, const ResolveUndoStep &, GameEventStorage &) const override
    {
    }
};

} // namespace

namespace effecthandlers
{

std::shared_ptr<const EffectHandler> makePeekRevealHandler()
{
    return std::make_shared<PeekRevealHandler>();
}

} // namespace effecthandlers
