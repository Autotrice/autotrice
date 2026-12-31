/** @file t8_687d2_garland_monarch_control_test.cpp
 *  @brief t8-687d2: Garland, Royal Kidnapper: an Effect-hosted `GainControl$ You` on the imprinted creature, held
 *         while the remembered player is the monarch.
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
#include <libcockatrice/protocol/pb/command_concede.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_designation.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{

class QuietRng : public RNG_Abstract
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

const char *kGarland =
    "Name:Garland, Royal Kidnapper\nManaCost:3 B B\nTypes:Legendary Creature Human Knight\nPT:4/4\n"
    "T:Mode$ BecomeMonarch | ValidPlayer$ Opponent | TriggerZones$ Battlefield | Execute$ TrigEffect | "
    "TriggerDescription$ Whenever an opponent becomes the monarch, gain control of target creature that player "
    "controls for as long as that player is the monarch.\n"
    "SVar:TrigEffect:DB$ Effect | ValidTgts$ Creature.ControlledBy TriggeredPlayer | RememberObjects$ TriggeredPlayer "
    "| "
    "ImprintCards$ Targeted | StaticAbilities$ STControl | Triggers$ ExileMe | SVars$ X,ExileMe | Duration$ Permanent\n"
    "SVar:STControl:Mode$ Continuous | GainControl$ You | Affected$ Card.IsImprinted | CheckSVar$ X | SVarCompare$ EQ1 "
    "| Description$ You control the creature.\n"
    "SVar:ExileMe:Mode$ Always | TriggerZones$ Command | CheckSVar$ X | SVarCompare$ EQ0 | Execute$ DBExile | "
    "Static$ True\n"
    "SVar:DBExile:DB$ ChangeZone | Origin$ Command | Destination$ Exile | Defined$ Self\n"
    "SVar:X:PlayerCountRememberedPlayer$HasPropertyisMonarch\n";

const char *kScripts[][2] = {
    {"garland", kGarland},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    deck.addCard("Garland, Royal Kidnapper", "main");
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class T8_687d2GarlandTest : public ::testing::Test
{
protected:
    QuietRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        server.library.addTokenScript("c_a_treasure_sac",
                                      "Name:Treasure Token\nManaCost:no cost\nTypes:Artifact Treasure\n"
                                      "A:AB$ Mana | Cost$ T Sac<1/CARDNAME/this token> | Produced$ Any | Amount$ 1\n");
        for (int i = 0; i < 3; ++i) {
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

    void startGame(bool commander = true, bool automate = true)
    {
        GameConfig config{.creatorInfo = users[0],
                          .gameId = 1,
                          .description = QString(),
                          .password = QString(),
                          .maxPlayers = 3,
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
                          .commanderRules = commander,
                          .automateCardEffects = automate};
        game = new Server_Game(config, &room);
        ResponseContainer rc(0);
        for (auto *ui : uis) {
            game->addPlayer(ui, rc, GameRoleInfo{}, false);
        }
        const auto all = game->getPlayers();
        for (int i = 0; i < 3; ++i) {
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

    static Server_Card *put(Server_Player *player, const QString &name, const char *to = ZoneNames::TABLE)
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

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        ResponseContainer rc(0);
        resolveFromUnder(player, cmd.card_id(), ges);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    Response::ResponseCode send(Server_Player *player, const GameCommand &command)
    {
        ResponseContainer rc(0);
        GameEventStorage ges;
        resolveFromUnder(player, command, ges);
        const Response::ResponseCode response = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    void setMonarch(Server_Player *holder, Server_Player *by)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_SetDesignation::ext);
        cmd->set_designation(Command_SetDesignation::MONARCH);
        cmd->set_player_id(holder->getPlayerId());
        ASSERT_EQ(send(by, command), Response::RespOk);
    }

    Server_Card *offerOf(Server_Player *player)
    {
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger() && !card->isOfferedAbility()) {
                return card;
            }
        }
        return nullptr;
    }

    /// Players[1] becomes the monarch and Garland's offered trigger is aimed at @p victim and resolved.
    void stealWithGarland(Server_Card *victim)
    {
        setMonarch(players[1], players[0]);
        Server_Card *offer = offerOf(players[0]);
        ASSERT_NE(offer, nullptr);
        GameCommand arrow;
        auto *a = arrow.MutableExtension(Command_CreateArrow::ext);
        a->set_start_player_id(players[0]->getPlayerId());
        a->set_start_zone(ZoneNames::STACK);
        a->set_start_card_id(offer->getId());
        a->set_target_player_id(players[1]->getPlayerId());
        a->set_target_zone(ZoneNames::TABLE);
        a->set_target_card_id(victim->getId());
        ASSERT_EQ(send(players[0], arrow), Response::RespOk);
        GameCommand resolveCmd;
        resolveCmd.MutableExtension(Command_ResolveCard::ext)->set_card_id(offer->getId());
        ASSERT_EQ(send(players[0], resolveCmd), Response::RespOk);
    }

    static bool onTable(Server_Player *player, Server_Card *card)
    {
        return zone(player, ZoneNames::TABLE)->getCards().contains(card);
    }
};

QStringList faceReasons(const QString &text)
{
    const rules::CardScript script = rules::CardScript::parse(text);
    if (script.faces.isEmpty()) {
        return {QStringLiteral("unparsed")};
    }
    const rules::FaceSupport support = rules::checkSupport(script.faces.first());
    QStringList reasons = support.vetoReasons;
    for (const rules::AbilitySupport &ability : support.abilities) {
        reasons += ability.reasons;
    }
    reasons.removeDuplicates();
    return reasons;
}

TEST(T8_687d2GarlandSupport, GarlandIsSupported)
{
    const QStringList reasons = faceReasons(QString::fromLatin1(kGarland));
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(QStringLiteral(", ")).toStdString();
}

TEST(T8_687d2GarlandSupport, GreaterOrEqualOneGateIsAlsoSupported)
{
    QString text = QString::fromLatin1(kGarland);
    text.replace(QStringLiteral("SVarCompare$ EQ1"), QStringLiteral("SVarCompare$ GE1"));
    const QStringList reasons = faceReasons(text);
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(QStringLiteral(", ")).toStdString();
}

TEST(T8_687d2GarlandSupport, AnotherAlwaysTriggerStaysManual)
{
    QString text = QString::fromLatin1(kGarland);
    text.replace(QStringLiteral("CheckSVar$ X | SVarCompare$ EQ0"), QStringLiteral("CheckSVar$ X | SVarCompare$ EQ2"));
    EXPECT_FALSE(faceReasons(text).isEmpty());
}

TEST(T8_687d2GarlandSupport, GainControlWithoutTheMonarchGateStaysManual)
{
    QString text = QString::fromLatin1(kGarland);
    text.replace(QStringLiteral("PlayerCountRememberedPlayer$HasPropertyisMonarch"),
                 QStringLiteral("PlayerCountRememberedPlayer$HasPropertyisPoisoned"));
    EXPECT_FALSE(faceReasons(text).isEmpty());
}

TEST_F(T8_687d2GarlandTest, ControlLastsWhileTheRememberedPlayerIsTheMonarch)
{
    startGame();
    Server_Card *garland = put(players[0], QStringLiteral("Garland, Royal Kidnapper"));
    Server_Card *bear = put(players[1], QStringLiteral("Test Bear"));
    ASSERT_TRUE(garland && bear);
    stealWithGarland(bear);
    EXPECT_TRUE(onTable(players[0], bear)) << "Garland's controller took the creature";
    setMonarch(players[2], players[0]);
    EXPECT_TRUE(onTable(players[1], bear)) << "the opponent lost the monarchy: control returns";
}

TEST_F(T8_687d2GarlandTest, ControlIsNotRegainedWhenTheOpponentBecomesMonarchAgain)
{
    startGame();
    put(players[0], QStringLiteral("Garland, Royal Kidnapper"));
    Server_Card *bear = put(players[1], QStringLiteral("Test Bear"));
    stealWithGarland(bear);
    setMonarch(players[2], players[0]);
    ASSERT_TRUE(onTable(players[1], bear));
    setMonarch(players[1], players[0]);
    EXPECT_TRUE(onTable(players[1], bear)) << "the effect dropped when its gate failed";
}

TEST_F(T8_687d2GarlandTest, GarlandLeavingDoesNotReturnTheCreature)
{
    startGame();
    Server_Card *garland = put(players[0], QStringLiteral("Garland, Royal Kidnapper"));
    Server_Card *bear = put(players[1], QStringLiteral("Test Bear"));
    stealWithGarland(bear);
    ASSERT_TRUE(onTable(players[0], bear));
    CardToMove move;
    move.set_card_id(garland->getId());
    GameEventStorage ges;
    ASSERT_EQ(players[0]->moveCard(ges, zone(players[0], ZoneNames::TABLE), {&move}, zone(players[0], ZoneNames::GRAVE),
                                   0, 0),
              Response::RespOk);
    ges.sendToGame(game);
    EXPECT_TRUE(onTable(players[0], bear));
}

TEST_F(T8_687d2GarlandTest, UndoOfTheTriggerReturnsTheCreature)
{
    startGame();
    put(players[0], QStringLiteral("Garland, Royal Kidnapper"));
    Server_Card *bear = put(players[1], QStringLiteral("Test Bear"));
    stealWithGarland(bear);
    ASSERT_TRUE(onTable(players[0], bear));
    GameCommand undo;
    undo.MutableExtension(Command_UndoResolve::ext);
    ASSERT_EQ(send(players[0], undo), Response::RespOk);
    EXPECT_TRUE(onTable(players[1], bear));
}

} // namespace
