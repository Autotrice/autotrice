/** @file t8_799_zone_origin_lists_and_command_test.cpp
 *  @brief ChangeZoneAll from the command zone onto the battlefield: the support check and the resolve.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_effect_statics.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <algorithm>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{

class LowestRng : public RNG_Abstract
{
public:
    unsigned int rand(int min, int) override
    {
        return static_cast<unsigned int>(min);
    }
};

class QuietUserInterface : public Server_AbstractUserInterface
{
public:
    QuietUserInterface(Server *_server, const ServerInfo_User &_userInfo) : Server_AbstractUserInterface(_server)
    {
        setUserInfo(_userInfo);
    }
    int getLastCommandTime() const override
    {
        return 0;
    }
    bool addSaidMessageSize(int) override
    {
        return true;
    }
    void sendProtocolItem(const Response &) override
    {
    }
    void sendProtocolItem(const SessionEvent &) override
    {
    }
    void sendProtocolItem(const GameEventContainer &) override
    {
    }
    void sendProtocolItem(const RoomEvent &) override
    {
    }
};

class ScriptedServer : public FakeServer
{
public:
    rules::CardScriptLibrary library;
    const rules::CardScriptLibrary *getCardScriptLibrary() const override
    {
        return &library;
    }
};

const char *kScripts[][2] = {
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"recall", "Name:Test Recall\nManaCost:2 W\nTypes:Sorcery\n"
               "A:SP$ ChangeZoneAll | ChangeType$ Card | Origin$ Command | Destination$ Battlefield\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 4; ++i) {
        deck.addCard("Test Recall", "main");
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

bool supported(const char *ability)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:B\nTypes:Sorcery\nA:SP$ ChangeZoneAll | ") +
                         QString::fromLatin1(ability) + QLatin1Char('\n');
    const rules::FaceSupport s = rules::checkSupport(rules::CardScript::parse(text).faces[0]);
    return s.abilities.size() == 1 && s.abilities[0].supported;
}

class CommandOriginTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[2];
    QuietUserInterface *uis[2] = {};
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
        }
        for (int i = 0; i < 2; ++i) {
            users[i].set_name(std::string(1, char('A' + i)));
            users[i].set_user_level(ServerInfo_User::IsRegistered);
            uis[i] = new QuietUserInterface(&server, users[i]);
        }
    }

    void TearDown() override
    {
        delete game;
        for (auto *ui : uis) {
            delete ui;
        }
        rng = nullptr;
    }

    void startGame()
    {
        GameConfig config{.creatorInfo = users[0],
                          .gameId = 1,
                          .description = QString(),
                          .password = QString(),
                          .maxPlayers = 2,
                          .gameTypes = QList<int>(),
                          .onlyBuddies = false,
                          .onlyRegistered = false,
                          .spectatorsAllowed = false,
                          .spectatorsNeedPassword = false,
                          .spectatorsCanTalk = false,
                          .spectatorsSeeEverything = false,
                          .startingLifeTotal = 40,
                          .shareDecklistsOnLoad = false,
                          .shufflePlayers = false,
                          .commanderRules = true,
                          .automateCardEffects = true};
        game = new Server_Game(config, &room);
        ResponseContainer rc(0);
        for (auto *ui : uis) {
            game->addPlayer(ui, rc, GameRoleInfo{}, false);
        }
        const auto all = game->getPlayers();
        for (int i = 0; i < 2; ++i) {
            players[i] = qobject_cast<Server_Player *>(all.value(i));
            ASSERT_NE(players[i], nullptr);
            Command_DeckSelect cmd;
            cmd.set_deck(makeDeck());
            GameEventStorage ges;
            ASSERT_EQ(players[i]->cmdDeckSelect(cmd, rc, ges), Response::RespOk);
            players[i]->setReadyStart(true);
        }
        QMetaObject::invokeMethod(game, "doStartGameIfReady", Qt::DirectConnection, Q_ARG(bool, false));
        ASSERT_TRUE(game->getGameStarted());
        keepAllOpeningHands(game);
    }

    static Server_Card *put(Server_Player *player, const QString &name, const char *zone)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *to = player->getZones().value(zone);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, to, 0, 0), Response::RespOk);
                return to->getCards().last();
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }
};
} // namespace

TEST(T8_799_CommandOrigin, SupportCheckReadsCommandToBattlefieldOnly)
{
    EXPECT_TRUE(
        supported("ChangeType$ Card.IsCommander | Origin$ Command | Destination$ Battlefield | GainControl$ True"));
    EXPECT_FALSE(supported("ChangeType$ Card | Origin$ Command | Destination$ Graveyard"));
    EXPECT_FALSE(supported("ChangeType$ Card | Origin$ Command | Destination$ Battlefield | ValidTgts$ Player"));
}

TEST_F(CommandOriginTest, EveryCardInTheCommandZoneEntersTheBattlefield)
{
    startGame();
    Server_Card *own = put(players[0], "Test Bear", ZoneNames::COMMAND);
    Server_Card *theirs = put(players[1], "Test Bear", ZoneNames::COMMAND);
    ASSERT_NE(own, nullptr);
    ASSERT_NE(theirs, nullptr);
    Server_Card *spell = put(players[0], "Test Recall", ZoneNames::STACK);
    Command_ResolveCard cmd;
    cmd.set_card_id(spell->getId());
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdResolveCard(cmd, rc, ges), Response::RespOk);
    EXPECT_EQ(players[0]->getZones().value(ZoneNames::COMMAND)->getCards().size(), 0);
    EXPECT_EQ(players[1]->getZones().value(ZoneNames::COMMAND)->getCards().size(), 0);
    EXPECT_EQ(players[0]->getZones().value(ZoneNames::TABLE)->getCards().size(), 1);
    EXPECT_EQ(players[1]->getZones().value(ZoneNames::TABLE)->getCards().size(), 1);
}

namespace
{
bool cardSupported(const char *script)
{
    const rules::FaceSupport s = rules::checkSupport(rules::CardScript::parse(QString::fromLatin1(script)).faces[0]);
    if (s.abilities.isEmpty()) {
        return false;
    }
    return std::all_of(s.abilities.cbegin(), s.abilities.cend(), [](const auto &a) { return a.supported; });
}

const char *kMillThenPick =
    "Name:Test Miller\nManaCost:2\nTypes:Artifact\n"
    "A:AB$ Mill | Cost$ 0 | NumCards$ 3 | Defined$ You | Imprint$ True | SubAbility$ DBPick\n"
    "SVar:DBPick:DB$ ChangeZone | Origin$ Graveyard,Exile | Destination$ Hand | ChangeType$ Land.YouOwn+IsImprinted | "
    "RememberChanged$ True | Hidden$ True | Optional$ True | SubAbility$ DBCleanup\n"
    "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True | ClearImprinted$ True\n";
} // namespace

TEST(T8_799_GraveyardOrExilePick, ReadsAPickAmongTheImprintedCards)
{
    EXPECT_TRUE(cardSupported(kMillThenPick));
}

TEST(T8_799_GraveyardOrExilePick, StillRefusesAPickThatNamesNeitherMemory)
{
    EXPECT_FALSE(cardSupported("Name:Test\nManaCost:2\nTypes:Artifact\n"
                               "A:AB$ ChangeZone | Cost$ 0 | Origin$ Graveyard,Exile | Destination$ Hand | "
                               "ChangeType$ Land.YouOwn | Hidden$ True\n"));
}
