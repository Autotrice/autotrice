/** @file reducecost_relative_test.cpp
 *  @brief `Relative$ True` on a ReduceCost that prices only its own spell is read like any computed amount.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/response_pay_cost.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/cost_modifier.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>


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
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    // Twice the creatures in your graveyard, never below zero generic mana.
    {"husk", "Name:Test Husk\nManaCost:6 B\nTypes:Creature Insect\nPT:4/4\n"
             "S:Mode$ ReduceCost | ValidCard$ Card.Self | Type$ Spell | Amount$ Y | EffectZone$ All | Relative$ True\n"
             "SVar:X:Count$ValidGraveyard Creature.YouOwn\n"
             "SVar:Y:SVar$X/Times.2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Bear", "Test Husk"}) {
        for (int i = 0; i < 6; ++i) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class ReduceCostRelativeTest : public ::testing::Test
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
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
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
                          .commanderRules = false,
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

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    static Server_Card *put(Server_Player *player, const QString &name, const char *to)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() == name) {
                    const QList<Server_Card *> before = zone(player, to)->getCards();
                    CardToMove move;
                    move.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? i : cards[i]->getId());
                    GameEventStorage ges;
                    EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, to), 0, 0),
                              Response::RespOk);
                    for (Server_Card *moved : zone(player, to)->getCards()) {
                        if (!before.contains(moved)) {
                            return moved;
                        }
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static std::string priced(Server_Player *player, const Server_Card *spell)
    {
        GameEventStorage ges;
        ResponseContainer rc(0);
        Command_PayCost cmd;
        cmd.set_card_id(spell->getId());
        cmd.set_preview(true);
        EXPECT_EQ(player->cmdPayCost(cmd, rc, ges), Response::RespOk);
        auto *response = dynamic_cast<Response_PayCost *>(rc.getResponseExtension());
        return response ? response->cost() : std::string();
    }
};

rules::CostModifier parse(const char *line, const QMap<QString, QString> &svars = {})
{
    return rules::CostModifier::parse(rules::ScriptAbility::parse(QString::fromLatin1(line)), svars);
}

TEST(ReduceCostRelativeParse, ReadableUnlessTheCountIsPaidWhileCasting)
{
    const QMap<QString, QString> svars = {{"X", "Count$ValidGraveyard Creature.YouOwn"}, {"Y", "SVar$X/Times.2"}};
    const auto self = parse("Mode$ ReduceCost | ValidCard$ Card.Self | Type$ Spell | Amount$ Y | Relative$ True", svars);
    EXPECT_TRUE(self.isSupported()) << self.reasons.join(",").toStdString();
    // Another card's static reads a board count from the caster's side of the table (automated by #1806)...
    const auto other =
        parse("Mode$ ReduceCost | ValidCard$ Card | Type$ Spell | Activator$ You | Amount$ Y | Relative$ True", svars);
    EXPECT_TRUE(other.isSupported()) << other.reasons.join(",").toStdString();
    // ...but not a count of what is paid while casting the spell being priced.
    EXPECT_FALSE(parse("Mode$ ReduceCost | ValidCard$ Card | Type$ Spell | Activator$ You | Amount$ Z | Relative$ True",
                       {{"Z", "Count$xPaid"}})
                     .isSupported());
    // Counts read at cast time of the spell's own costs stay manual.
    EXPECT_FALSE(
        parse("Mode$ ReduceCost | ValidCard$ Card.Self | Type$ Spell | Amount$ Z | Relative$ True", {{"Z", "Count$xPaid"}})
            .isSupported());
}

TEST(ReduceCostRelativeParse, CastTimeValuesStayManualInEveryShape)
{
    const char *line = "Mode$ ReduceCost | ValidCard$ Card.Self | Type$ Spell | Amount$ %1 | Relative$ True";
    const auto refused = [&](const char *amount, const QMap<QString, QString> &svars) {
        const auto mod = parse(QString::fromLatin1(line).arg(QString::fromLatin1(amount)).toLatin1().constData(), svars);
        return !mod.isSupported();
    };
    // Announce$-filled placeholders (Explosive Singularity, March of ...).
    EXPECT_TRUE(refused("Tapped", {{"Tapped", "Number$0"}}));
    EXPECT_TRUE(refused("Y", {{"Y", "SVar$Exiled/Times.2"}, {"Exiled", "Number$0"}}));
    // xPaid on the right of an operator, inside Compare, behind a minus, and as a bare SVar.
    EXPECT_TRUE(refused("A", {{"A", "SVar$B/Plus.X"}, {"B", "Count$ValidGraveyard Creature.YouOwn"}, {"X", "Count$xPaid"}}));
    EXPECT_TRUE(refused("A", {{"A", "Count$Compare X GE1.5.3"}, {"X", "Count$xPaid"}}));
    EXPECT_TRUE(refused("-X", {{"X", "Count$xPaid"}}));
    EXPECT_TRUE(refused("X", {{"X", "Count$xPaid"}}));
    // Paid/targeted/checked while casting.
    EXPECT_TRUE(refused("X", {{"X", "Count$CostPaid"}}));
    EXPECT_TRUE(refused("X", {{"X", "Targeted$CardPower"}}));
    EXPECT_TRUE(refused("X", {{"X", "Count$CheckTgt"}}));
    // A board count still reads.
    EXPECT_FALSE(refused("X", {{"X", "Count$ValidGraveyard Creature.YouOwn"}}));
}

TEST_F(ReduceCostRelativeTest, TwiceTheGraveyardCreaturesAndNeverBelowZero)
{
    startGame();
    Server_Player *p = players[0];
    EXPECT_EQ(priced(p, put(p, "Test Husk", ZoneNames::STACK)), "6 B");
    put(p, "Test Bear", ZoneNames::GRAVE);
    put(p, "Test Bear", ZoneNames::GRAVE);
    EXPECT_EQ(priced(p, zone(p, ZoneNames::STACK)->getCards().first()), "2 B");
    put(p, "Test Bear", ZoneNames::GRAVE);
    put(p, "Test Bear", ZoneNames::GRAVE);
    EXPECT_EQ(priced(p, zone(p, ZoneNames::STACK)->getCards().first()), "B");
}

} // namespace
