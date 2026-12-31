/** @file t8_811_changezone_origin_zone_words_test.cpp
 *  @brief T8-811: ChangeZone / ChangeZoneAll origin zone words the zone reader refused. Scripts are the Forge
 *         card files read from FORGE_CARDSFOLDER (skipped when absent).
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "movecard_test_fixture.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QDir>
#include <QFile>
#include <QString>
#include <QStringList>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (every grouped movecard test links it).

namespace
{

using movecard_test::LowestRng;

using movecard_test::QuietUserInterface;

using movecard_test::ScriptedServer;

const char *kScripts[][2] = {
    {"digger", "Name:Test Digger\nManaCost:1\nTypes:Creature Thing\nPT:2/2\n"
               "A:AB$ ChangeZone | Cost$ 0 | Defined$ BottomOfLibrary | Origin$ Library | Destination$ Graveyard | "
               "SpellDescription$ Put the bottom card of your library into your graveyard.\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:3/3\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 4; ++i) {
        deck.addCard("Test Digger", "main");
        deck.addCard("Test Bear", "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

QStringList reasonsOf(const QString &file)
{
    const QString root = qEnvironmentVariable("FORGE_CARDSFOLDER");
    if (root.isEmpty()) {
        return {QStringLiteral("SKIP")};
    }
    QFile f(root + QLatin1Char('/') + file.left(1) + QLatin1Char('/') + file + QStringLiteral(".txt"));
    if (!f.open(QIODevice::ReadOnly)) {
        return {QStringLiteral("SKIP")};
    }
    const rules::CardScript script = rules::CardScript::parse(QString::fromUtf8(f.readAll()));
    QStringList out;
    for (const rules::CardFace &face : script.faces) {
        const rules::FaceSupport support = rules::checkSupport(face);
        for (const rules::AbilitySupport &a : support.abilities) {
            out += a.reasons;
        }
        out += support.vetoReasons;
    }
    out.removeDuplicates();
    return out;
}

class OriginWordsTest : public movecard_test::MoveCardTestBase<2, LowestRng, QuietUserInterface, ScriptedServer>
{
protected:
    void SetUp() override
    {
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        MoveCardTestBase::SetUp();
    }

    void startGame()
    {
        startSeatedGame({.deck = makeDeck()});
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    static Server_Card *putOnBattlefield(Server_Player *player, const QString &name)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() != name) {
                    continue;
                }
                const QList<Server_Card *> before = zone(player, ZoneNames::TABLE)->getCards();
                CardToMove move;
                move.set_card_id(QString::fromLatin1(from) == QLatin1String(ZoneNames::DECK) ? i : cards[i]->getId());
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, ZoneNames::TABLE), 0, 0),
                          Response::RespOk);
                for (Server_Card *moved : zone(player, ZoneNames::TABLE)->getCards()) {
                    if (!before.contains(moved)) {
                        return moved;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    /// Activates ability 0 of @p source and resolves it; returns the resolve code.
    Response::ResponseCode activateAndResolve(Server_Card *source)
    {
        Command_ActivateAbility activate;
        activate.set_card_id(source->getId());
        activate.set_ability_index(0);
        ResponseContainer rc(0);
        GameEventStorage activated;
        EXPECT_EQ(players[0]->cmdActivateAbility(activate, rc, activated), Response::RespOk);
        Server_Card *ability = zone(players[0], ZoneNames::STACK)->getCards().last();
        Command_ResolveCard resolve;
        resolve.set_card_id(ability->getId());
        GameEventStorage ges;
        return players[0]->cmdResolveCard(resolve, rc, ges);
    }
};

} // namespace

// `Defined$ BottomOfLibrary` with `RememberChanged$ True` feeds a chained DBChangeZone (Grenzo, Dungeon Warden); the
// server cannot plan that remembered chain, so the card stays refused.
TEST(T8811OriginWords, BottomOfLibraryRememberedChainStaysRefused)
{
    const QStringList reasons = reasonsOf(QStringLiteral("grenzo_dungeon_warden"));
    if (reasons == QStringList{QStringLiteral("SKIP")}) {
        GTEST_SKIP() << "no Forge card scripts (FORGE_CARDSFOLDER)";
    }
    EXPECT_TRUE(reasons.contains(QStringLiteral("param:ChangeZone.RememberChanged")))
        << reasons.join(',').toStdString();
}

TEST_F(OriginWordsTest, BottomCardOfLibraryGoesToGraveyardAndUndoPutsItBack)
{
    startGame();
    Server_Card *digger = putOnBattlefield(players[0], QStringLiteral("Test Digger"));
    ASSERT_NE(digger, nullptr);
    Server_CardZone *deck = zone(players[0], ZoneNames::DECK);
    Server_CardZone *grave = zone(players[0], ZoneNames::GRAVE);
    const QList<Server_Card *> before = deck->getCards();
    const QString bottomName = before.last()->getName();
    const int libraryBefore = before.size();
    const int graveBefore = grave->getCards().size();

    ASSERT_EQ(activateAndResolve(digger), Response::RespOk);
    EXPECT_EQ(deck->getCards().size(), libraryBefore - 1);
    ASSERT_EQ(grave->getCards().size(), graveBefore + 1);
    EXPECT_EQ(grave->getCards().last()->getName(), bottomName);

    Command_UndoResolve undo;
    ResponseContainer rc(0);
    GameEventStorage undone;
    ASSERT_EQ(players[0]->cmdUndoResolve(undo, rc, undone), Response::RespOk);
    EXPECT_EQ(grave->getCards().size(), graveBefore);
    ASSERT_EQ(deck->getCards().size(), libraryBefore);
    EXPECT_EQ(deck->getCards().last()->getName(), bottomName);
    for (int i = 0; i < libraryBefore - 1; ++i) {
        EXPECT_EQ(deck->getCards().at(i)->getName(), before.at(i)->getName());
    }
}
