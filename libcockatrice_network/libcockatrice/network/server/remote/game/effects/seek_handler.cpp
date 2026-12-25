// Seek: the resolve side. The support side is libcockatrice/rules/effects/seek.cpp.
// The caster puts Num random cards of their own library that match `Type$` into their hand. The random pick is made
// when the link is planned (planning changes nothing; the picks are card ids), and execute() skips a card that has left
// the library in the meantime. Nothing names a card in a message the table sees. The undo step keeps each card with the
// library position it was taken from, so the library is put back exactly.

#include "../effect_handler.h"
#include "../effect_support.h"
#include "../server_card.h"
#include "../server_cardzone.h"
#include "../server_game.h"
#include "../server_mutators.h"
#include "../server_player.h"
#include "../server_rules_support.h"

#include <QVariant>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/defined_spec.h>
#include <libcockatrice/rules/effects/seek_make_card.h>
#include <libcockatrice/rules/replacement_spec.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/valid_selector.h>
#include <libcockatrice/utility/zone_names.h>

using effecthandlers::findLivePlayer;
using effecthandlers::nameOf;

namespace
{

const QString kFamily = QStringLiteral("Seek");
const QString kIds = QStringLiteral("ids");
const QString kPositions = QStringLiteral("positions");

int positionOf(const Server_CardZone *deck, int cardId)
{
    const QList<Server_Card *> &cards = deck->getCards();
    for (int i = 0; i < cards.size(); ++i) {
        if (cards[i]->getId() == cardId) {
            return i;
        }
    }
    return -1;
}

QVariantList toVariants(const QList<int> &ints)
{
    QVariantList list;
    for (int i : ints) {
        list.append(i);
    }
    return list;
}

QList<int> fromVariants(const QVariant &value)
{
    QList<int> ints;
    for (const QVariant &v : value.toList()) {
        ints.append(v.toInt());
    }
    return ints;
}

class SeekEffect : public PlannedEffect
{
public:
    SeekEffect(Server_Player *_player, QList<int> _ids) : player(_player), ids(std::move(_ids))
    {
    }

    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &undoSteps) override
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *hand = player->getZones().value(ZoneNames::HAND);
        if (!deck || !hand) {
            return;
        }
        QList<int> moved;
        QList<int> positions;
        for (int id : ids) {
            const int pos = positionOf(deck, id);
            if (pos < 0) {
                continue;
            }
            CardToMove move;
            move.set_card_id(pos); // the library addresses cards by position
            if (mutators::moveCard(player, ges, deck, {&move}, hand, 0, 0) == Response::RespOk) {
                moved.append(id);
                positions.append(pos);
            }
        }
        if (moved.isEmpty()) {
            return;
        }
        ResolveUndoStep step;
        step.kind = ResolveUndoStep::Handler;
        step.handler = kFamily;
        step.playerId = player->getPlayerId();
        // A later link of this resolve may move the found card on out of the hand (`Origin$ Hand | Defined$
        // Remembered`); the resolver then skips this step's check, as the later undo puts the card back first.
        step.cardId = moved.first();
        step.data.insert(QStringLiteral("zone"), QString(ZoneNames::HAND));
        step.data.insert(kIds, toVariants(moved));
        step.data.insert(kPositions, toVariants(positions));
        undoSteps.append(step);
    }

private:
    Server_Player *player;
    QList<int> ids;
};

class SeekHandler : public EffectHandler
{
public:
    QString family() const override
    {
        return kFamily;
    }

    QStringList apis() const override
    {
        return {QStringLiteral("Seek")};
    }

    QString plan(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &out) const override
    {
        const QString manual = QStringLiteral("this seek is not resolved by the server yet");
        Server_Player *player = ctx.caster;
        Server_CardZone *deck = player ? player->getZones().value(ZoneNames::DECK) : nullptr;
        if (!deck || !player->getZones().value(ZoneNames::HAND)) {
            return QStringLiteral("the library is unavailable");
        }
        // DR2c: Defined$ Targeted / ParentTarget / TargetedController seeks the earlier target's player's library.
        const QString defined = link.param(QStringLiteral("Defined"), QStringLiteral("You")).trimmed();
        if (ctx.targeted) {
            return manual;
        }
        if (defined != QLatin1String("You")) {
            if (!rules::playerDefinedApis().contains(link.api) || !ctx.definedPlayers ||
                (defined != QLatin1String("Targeted") && defined != QLatin1String("ParentTarget") &&
                 defined != QLatin1String("TargetedController"))) {
                return manual;
            }
            const QList<Server_Player *> named = ctx.definedPlayers(defined);
            if (named.size() != 1) {
                return manual;
            }
            player = named.first();
            deck = player->getZones().value(ZoneNames::DECK);
            if (!deck || !player->getZones().value(ZoneNames::HAND)) {
                return QStringLiteral("the library is unavailable");
            }
        }
        int wanted = 1;
        if (!effectsupport::amountOf(link, QStringLiteral("Num"), ctx, &wanted, QStringLiteral("1")) || wanted < 0) {
            return manual;
        }
        // `Types$ A,B`: Num cards for each selector in turn, each card taken once. `Type$` is the one-selector case.
        QStringList selectorTexts;
        if (link.has(QStringLiteral("Types"))) {
            if (link.has(QStringLiteral("Type"))) {
                return manual;
            }
            selectorTexts = rules::seekTypesList(link.param(QStringLiteral("Types")));
        } else {
            selectorTexts.append(link.param(QStringLiteral("Type"), QStringLiteral("Card")));
        }
        int topN = 0;
        if (link.has(QStringLiteral("DefinedCards"))) {
            topN = rules::topNOfLibraryCount(link.param(QStringLiteral("DefinedCards")));
            if (topN == 0) {
                return manual;
            }
        }
        const bool remember = link.param(QStringLiteral("RememberFound")).trimmed() == QLatin1String("True");
        if (remember && !ctx.remembered) {
            return manual;
        }
        QList<Server_Card *> picked;
        QSet<const Server_Card *> taken;
        for (const QString &text : selectorTexts) {
            const rules::ValidSelector selector = rules::ValidSelector::parse(text, true, true, false, true);
            if (!selector.isSupported()) {
                return manual;
            }
            std::optional<int> selectorX;
            if (selector.usesX()) {
                int xv = 0;
                if (!effectsupport::evalAmount(selector.xVar, ctx, &xv)) {
                    return manual;
                }
                selectorX = xv;
            }
            // MostProminentCreatureTypeInLibrary: the creature subtypes tied for the most creature cards in the
            // library.
            bool libraryTypesKnown = false;
            QStringList libraryProminent;
            if (text.contains(QLatin1String("MostProminentCreatureTypeInLibrary"))) {
                QHash<QString, int> typeCounts;
                int changelings = 0; // a Changeling creature counts for every creature type (CR 702.73a)
                bool allRead = true;
                for (Server_Card *card : deck->getCards()) {
                    const rules::CardFacts read = serverrules::factsOf(*ctx.library, card, true, false);
                    if (!read.typesKnown) {
                        allRead = false;
                        break;
                    }
                    if (read.types.contains(QStringLiteral("Creature"))) {
                        if (read.changeling) {
                            ++changelings;
                        }
                        for (const QString &word : read.types) {
                            // A changeling's printed types are covered by the all-types bump below.
                            if (!read.changeling && rules::isCreatureTypeWord(word)) {
                                ++typeCounts[word];
                            }
                        }
                    }
                }
                if (allRead) {
                    libraryTypesKnown = true;
                    if (changelings > 0) {
                        for (auto it = typeCounts.begin(); it != typeCounts.end(); ++it) {
                            it.value() += changelings;
                        }
                    }
                    if (typeCounts.isEmpty() && changelings > 0) {
                        // Only Changelings: every creature type is tied at the changeling count, and the only
                        // creatures that can match are the Changelings themselves (each is every type).
                        libraryProminent.append(QStringLiteral("Changeling"));
                    }
                    int most = 0;
                    for (auto it = typeCounts.cbegin(); it != typeCounts.cend(); ++it) {
                        most = qMax(most, it.value());
                    }
                    for (auto it = typeCounts.cbegin(); it != typeCounts.cend(); ++it) {
                        if (it.value() == most) {
                            libraryProminent.append(it.key());
                        }
                    }
                }
            }
            QList<Server_Card *> candidates;
            int seen = 0;
            for (Server_Card *card : deck->getCards()) {
                // DefinedCards$ Top_N_OfLibrary: only the top N cards of the library are looked at.
                if (topN > 0 && seen++ >= topN) {
                    break;
                }
                if ((ctx.remembered && ctx.remembered->movedFromLibrary.contains(card)) || taken.contains(card)) {
                    continue; // an earlier link of this plan, or an earlier selector of this link, already takes it
                }
                rules::CardFacts facts = serverrules::factsOf(*ctx.library, card, true, false);
                facts.xValue = selectorX;
                facts.libraryCreatureTypesKnown = libraryTypesKnown;
                facts.libraryProminentCreatureTypes = libraryProminent;
                facts.ownerKnown = true; // a library is its owner's
                facts.youOwn = true;
                const rules::Match m = selector.matches(facts);
                if (m == rules::Match::Unknown) {
                    return QStringLiteral("a card in the library can't be checked against %1; seek by hand").arg(text);
                }
                if (m == rules::Match::Yes) {
                    candidates.append(card);
                }
            }
            const int count = qMin(wanted, int(candidates.size()));
            for (int i = 0; i < count; ++i) {
                const int j = int(rng->rand(i, int(candidates.size()) - 1));
                candidates.swapItemsAt(i, j);
                picked.append(candidates.at(i));
                taken.insert(candidates.at(i));
            }
        }
        for (const Server_Card *card : picked) {
            if (const Server_Card *replacer =
                    effectsupport::blockingReplacer(*ctx.library, ctx.players, rules::ReplacementSpec::MoveEvent, card,
                                                    QStringLiteral("Library"), QStringLiteral("Hand"))) {
                return QStringLiteral("%1 changes where cards go; resolve it by hand").arg(nameOf(replacer));
            }
        }
        if (ctx.remembered) {
            if (remember) {
                for (Server_Card *card : picked) {
                    if (!ctx.remembered->cards.contains(card)) {
                        ctx.remembered->cards.append(card);
                    }
                }
                ctx.remembered->produced = true;
            }
            for (const Server_Card *card : picked) {
                ctx.remembered->movedFromLibrary.insert(card);
            }
        }
        QList<int> ids;
        for (const Server_Card *card : picked) {
            ids.append(card->getId());
        }
        if (!ids.isEmpty()) {
            out.effects.append(std::make_shared<SeekEffect>(player, ids));
        }
        return {};
    }

    QString checkUndo(Server_Game *game, const ResolveUndoStep &step) const override
    {
        Server_Player *p = findLivePlayer(game, step.playerId);
        Server_CardZone *deck = p ? p->getZones().value(ZoneNames::DECK) : nullptr;
        Server_CardZone *hand = p ? p->getZones().value(ZoneNames::HAND) : nullptr;
        if (!deck || !hand) {
            return QStringLiteral("the player who sought is no longer in the game");
        }
        const QList<int> ids = fromVariants(step.data.value(kIds));
        const QList<int> positions = fromVariants(step.data.value(kPositions));
        int librarySize = int(deck->getCards().size());
        for (int i = int(ids.size()) - 1; i >= 0; --i) {
            if (!hand->getCard(ids[i])) {
                return QStringLiteral("a card taken by the seek has left %1's hand").arg(p->getPlayerName());
            }
            if (positions.value(i) > librarySize) {
                return QStringLiteral("%1's library has changed since the seek").arg(p->getPlayerName());
            }
            ++librarySize;
        }
        return {};
    }

    void undo(Server_Game *game, const ResolveUndoStep &step, GameEventStorage &ges) const override
    {
        Server_Player *p = findLivePlayer(game, step.playerId);
        Server_CardZone *deck = p->getZones().value(ZoneNames::DECK);
        Server_CardZone *hand = p->getZones().value(ZoneNames::HAND);
        const QList<int> ids = fromVariants(step.data.value(kIds));
        const QList<int> positions = fromVariants(step.data.value(kPositions));
        for (int i = int(ids.size()) - 1; i >= 0; --i) {
            CardToMove move;
            move.set_card_id(ids[i]);
            mutators::moveCard(p, ges, hand, {&move}, deck, positions.value(i), 0, false);
        }
    }
};

} // namespace

namespace effecthandlers
{
std::shared_ptr<const EffectHandler> makeSeekHandler(); // declared in effect_handler.cpp, not the header
}

std::shared_ptr<const EffectHandler> effecthandlers::makeSeekHandler()
{
    return std::make_shared<SeekHandler>();
}
